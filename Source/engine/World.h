// syntkiestra: instruments beyond the symphony orchestra.
//
// Every seat of the orchestra can be taken by another instrument. Bowed, blown and sung ones are
// spectral players like the rest of the orchestra (Timbre.h), with their own
//  - source: how the harmonics fall away, odd or even, and how that changes with dynamics;
//  - response: the resonance curve of the body, bore or vocal tract, plus a fine structure of narrow
//    resonances that differs from player to player. The curve is read at the frequency of every
//    partial, so vibrato and slides move the partials across the resonances and each one shimmers
//    in its own way, as on a real instrument;
//  - habits: vibrato, slides, ornaments, breath and bow (struct Def).
// Plucked ones are physical models of the string (Pluck.h).
//
// Where the numbers come from:
//  - erhu: the resonance curve, noise and pitch unsteadiness were measured from the CC0 recordings
//    of sfzinstruments/aliexpress-erhu (its box is a 13 cm tube closed by a skin at one end);
//  - guzheng: decay times, stiffness and partial levels were measured from a CC0 recording
//    (freesound 396868), checked against the dan tranh of VCSL (CC0);
//  - horsehead fiddle: strongest near 250, 500, 800 and 1400 Hz (published measurements);
//  - throat singing: two merged formants lift one harmonic 15 to 35 dB above its neighbours at
//    1 to 2 kHz (Bergevin et al., eLife 2020);
//  - long song: vibrato 5.1 Hz, trill 6.1 Hz and 3.7 semitones wide with pitch and loudness in
//    opposite phase (Pillot-Loiseau et al.);
//  - suona, guan, sheng, xiao, limbe, ever buree: from descriptions and related instruments;
//  - viol, harmonium, shehnai: resonance curves measured from recordings of single notes;
//  - singers: computed from the resonances of the vocal tract (see Tract below);
//  - duduk: harmonics as measured by Maugeais and Dalmont (Acta Acustica 2024);
//  - Irish fiddle, bagpipe, accordion, recorder: measured from recordings of single notes; uilleann pipes from
//    recorded phrases; haegeum: the body as measured by Noh, Park and Sung (2007), its vibrato (4 Hz, 60 to 150
//    cents) and that of the danso by Korean studies; daegeum: the National Gugak Center's single notes;
//    crumhorn and shawm: Campbell and Parks;
//  - wooden flute, tin whistle, nyckelharpa, dizi and zurna: measured from recordings of single notes (FolkData.h),
//    each with its own curve over height and loudness; the low whistle is the same whistle, twice as long;
//  - concertina, ajaeng, piri, taepyeongso, vielle, rebec, hurdy-gurdy, portative organ:
//    from descriptions and related instruments;
//  - solo violin to tuba, and all of the symphony's sections: measured at every height and loudness (Players.h). Their curves below are an
//    average of that, for the workshop, where the body of one meets the string of another;
//  - Hardanger fiddle, tagelharpa, sarangi, esraj, bansuri, ney, kemenche, kamancheh,
//    yayli tanbur, lur, goat horn, willow flute: from descriptions and related instruments;
//  - upright and felt piano: two uprights measured note by note (PianoData.h). The felt one is the same piano with what a strip of felt takes away;
//  - glass harmonica: measured from rubbed wine glasses. Tape violins, celli, flutes and choir: measured from the notes of an old tape
//    keyboard, its wow and flutter included;
//  - ondes Martenot: its drawer of timbres as described by Francois (2008): sine, triangle, even harmonics, square, narrow pulse. String machine: a
//    sawtooth through three moving delays, the circuit of the Dutch ones of the seventies. Theremin: a rounded wave through an old loudspeaker;
//  - cimbalom: struck strings on the modes of a hammered dulcimer (Brigham Young University, 2011);
//  - musical saw, village fiddle, kontra, basy, kaval, gajdy: from descriptions and related instruments. The fujara is a bass recorder's voice
//    (measured), an octave lower and with much more air.
//  - erhu, gaohu, zhonghu, suona, guan, xiao, dizi, haegeum, ajaeng, piri, taepyeongso and the portative organ: measured in 2.6 from notes cut out
//    of recorded music and from organ pipes (FolkData.h, tools/measure). The four voices of the choir: fitted to nineteen singers (VocalSet);
//  - guqin: a plucked string (Pluck.h) whose left hand is in the engine, both measured (GuqinSonGest).
// No recordings are included or played back.
#pragma once
#include "Timbre.h"
#include "Technique.h"
#include "Air.h"
#include <array>
#include <vector>

namespace sk::world
{
enum Id { SYMPHONIC, GAOHU, ERHU, ZHONGHU, GEHU, PIPA, GUZHENG, RUAN, DIZI, XIAO, SHENG, SUONA, GUAN,
          MORIN, IKH, YATGA, LIMBE, EVER, THROAT, LONGSONG,
          SOPRANO, ALTO, TENOR, BASS, TREBLE, BALKAN,
          HARDANGER, NYCKELHARPA, TAGELHARPA, GAMBA, WILLOW, GOATHORN, LUR, KANTELE,
          SARANGI, ESRAJ, BANSURI, SHEHNAI, HARMONIUM, SITAR, SAROD, TANPURA,
          NEY, DUDUK, ZURNA, KEMENCHE, KAMANCHEH, YAYLI, OUD, QANUN,
          FIDDLE, IRFLUTE, WHISTLE, LOWWHISTLE, PIPES, CONCERTINA, ACCORDION, WIREHARP, HARP, BOUZOUKI, BANJO, SEANNOS,
          HAEGEUM, AJAENG, GAYAGEUM, GEOMUNGO, DAEGEUM, DANSO, PIRI, TAEPYEONGSO, PANSORI,
          VIELLE, REBEC, HURDY, RECORDER, SHAWM, CRUMHORN, BAGPIPE, PORTATIVE, PSALTERY, LUTE, BRAYHARP, CHANT,
          SOLO_VIOLIN, SOLO_VIOLA, SOLO_CELLO, SOLO_BASS, SOLO_FLUTE, SOLO_OBOE, SOLO_CLARINET, SOLO_BASSOON, SOLO_HORN, SOLO_TRUMPET, SOLO_TROMBONE, SOLO_TUBA,
          OWN1, OWN_END = OWN1 + 8,
          // (whatever is added comes after them, so that every instrument keeps its number)
          UPRIGHT = OWN_END, FELTPIANO, SAW, GLASSHARM,
          ONDES, THEREMIN, STRINGMACHINE, TAPEVIOLINS, TAPECELLI, TAPEFLUTE, TAPECHOIR,
          VILLAGEFIDDLE, KONTRA, BASY, KAVAL, FUJARA, GAJDY, CIMBALOM, GUQIN,
          NOBODY,   // an empty seat. Never heard and never drawn from: the engine only asks whether it is this one
          kInstruments };
constexpr int kOwn = 8;   // seats for instruments put together or taught (Own.h)
constexpr bool isOwn (int id) { return id >= OWN1 && id < OWN_END; }
enum Orchestra { W_SYMPHONY, W_CHINESE, W_MONGOLIAN, W_CHOIR, W_BALKAN, W_NORTH, W_INDIAN, W_MIDEAST, W_IRISH, W_KOREAN, W_MEDIEVAL, W_PARLOUR, W_ELECTRIC, W_CARPATHIAN, kOrchestras };
enum Kind { K_ORCH, K_BOWED, K_PLUCKED, K_FLUTE, K_REED, K_FREEREED, K_VOICE, K_PURE };   // (pure: a blade, a glass, a circuit. Nobody in the orchestra is related to it)
enum Orn { O_PLAIN, O_HUQIN, O_FLUTE, O_REED, O_PLUCK, O_VOICE, O_STEPPE, O_BALKAN, O_NORDIC, O_INDIAN, O_MAQAM, O_IRISH, O_KOREAN, O_MEDIEVAL, O_CARPATHIAN, kOrns };   // which decorations it likes

// Which instrument sits where, for each orchestra: V1 V2 VA VC CB WW HN TP LB and the soloist
constexpr const char* kOrchestraNames[kOrchestras] = { "Symphony", "Chinese", "Mongolian", "Choir", "Balkan choir", "Old North", "Indian", "Middle East", "Irish", "Korean", "Medieval", "Parlour", "Early electric", "Carpathian" };
constexpr int kSeats[kOrchestras][kNumSections] = {
    { SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC },
    { ERHU, ERHU, ZHONGHU, GEHU, GEHU, DIZI, SHENG, SUONA, PIPA, ERHU },
    { MORIN, MORIN, MORIN, IKH, IKH, LIMBE, THROAT, LONGSONG, YATGA, MORIN },
    { SOPRANO, ALTO, TENOR, BASS, BASS, TREBLE, TENOR, SOPRANO, BASS, SOPRANO },
    { BALKAN, BALKAN, BALKAN, BALKAN, BASS, BALKAN, BALKAN, BALKAN, BASS, BALKAN },
    { HARDANGER, NYCKELHARPA, TAGELHARPA, GAMBA, GAMBA, WILLOW, GOATHORN, LUR, KANTELE, HARDANGER },
    { SARANGI, SARANGI, ESRAJ, ESRAJ, TANPURA, BANSURI, HARMONIUM, SHEHNAI, SITAR, BANSURI },
    { KEMENCHE, KAMANCHEH, YAYLI, YAYLI, YAYLI, NEY, DUDUK, QANUN, OUD, DUDUK },
    { FIDDLE, FIDDLE, CONCERTINA, SYMPHONIC, SYMPHONIC, IRFLUTE, PIPES, WHISTLE, WIREHARP, LOWWHISTLE },
    { HAEGEUM, HAEGEUM, AJAENG, AJAENG, AJAENG, DAEGEUM, PIRI, GAYAGEUM, GEOMUNGO, HAEGEUM },
    { VIELLE, REBEC, HURDY, VIELLE, VIELLE, RECORDER, PORTATIVE, SHAWM, BRAYHARP, VIELLE },
    { SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, SYMPHONIC, GLASSHARM, HARMONIUM, ONDES, FELTPIANO, SAW },
    { TAPEVIOLINS, STRINGMACHINE, STRINGMACHINE, TAPECELLI, ONDES, TAPEFLUTE, ONDES, THEREMIN, TAPECHOIR, THEREMIN },
    { VILLAGEFIDDLE, VILLAGEFIDDLE, KONTRA, BASY, BASY, KAVAL, FUJARA, GAJDY, CIMBALOM, KAVAL },
};

struct Pt { float hz, db; };

struct Def
{
    const char* name;
    int kind, family, orn;
    int top;               // singers and low horns: notes above this are taken an octave lower
    float levelDb;
    // source
    float tilt;            // dB per octave at mf
    float soft;            // extra dB per octave at pp
    float even;            // dB on the even harmonics (below the 10th)
    float beta;            // bow point (0: none)
    float ripple;          // depth of the fine resonances, dB
    // noise
    int airClass; float airDb, airSize;   // the colour (Air.h), louder or softer than it, and the size of the instrument
    // habits
    float vibCents, vibHz, vibVar;   // depth, speed, and how much the depth varies between notes
    float vibAm;           // loudness moving with the vibrato (breath), dB; negative: in opposite phase
    float vibDelay;        // scales the vibrato delay
    float attack;          // scales the attack time
    float glide;           // scales the time of legato transitions
    float scoop;           // how often and how far notes start from below, 0..1
    float rough;           // fast unsteadiness of pitch and colour, in cents
    float breaths;         // how often the bow turns or the player breathes (0: circular breathing)
    std::vector<Pt> curve; // response, dB
    std::vector<Pt> loud;  // what ff adds, dB
    int bottom = 0;        // singers: notes below this are taken an octave higher
    int tract = -1;        // singers with a computed vocal tract: which one
    float ringing = 0.0f;  // sympathetic strings, or open strings that ring along
    float spread = 1.0f;   // how far apart the players are in tune
    float h1 = 0.0f;       // extra on the fundamental, dB (whistles and recorders)
    float steady = 0.0f;   // blown from a bag or a bellows: how little the loudness follows the dynamics
    float grit = 0.0f;     // roughness that is always there
    float beat = 0.0f;     // two reeds to a note, this many cents apart
    float after = 0.0f;    // how long it sounds on by itself when it is let go, ms (a blade, a glass)
    float tape = 0.0f;     // played back from tape: wow, flutter and a start that slips
    float hzVar = 0.0f;    // how differently quick the vibrato of one note and the next can be, either way
    float grow = 0.0f;     // how much a vibrato begins narrow and slow and opens over a second or two
};

inline const std::array<Def, kInstruments>& makeDefs()
{
    // Measured erhu, relative to a 1/k source; good instruments speak a little more between 2.5 and 5 kHz.
    static const std::vector<Pt> hu = { { 60, -26 }, { 150, -16 }, { 230, -9 }, { 300, -5.5f }, { 400, -2.5f }, { 520, 0 }, { 655, -0.5f }, { 825, 0 }, { 1040, 0.3f }, { 1167, -4.6f },
        { 1310, -4.2f }, { 1471, 0.2f }, { 1651, -11.5f }, { 1853, -8.8f }, { 2080, -9.5f }, { 2335, -9.0f }, { 2621, -4.8f }, { 2942, -4.6f }, { 3302, -3.8f }, { 3706, -5.5f }, { 4160, -2.5f },
        { 4669, -3.0f }, { 5241, -10.5f }, { 5883, -10 }, { 6604, -12 }, { 7412, -14 }, { 8320, -15.5f }, { 10483, -16.5f }, { 13207, -26 }, { 18000, -42 } };
    static const std::vector<Pt> huLoud = { { 200, 0 }, { 900, 0 }, { 1800, 3 }, { 3200, 7 }, { 5000, 9 }, { 9000, 12 } };
    static const std::vector<Pt> geh = { { 40, -10 }, { 70, -4 }, { 110, -1 }, { 180, 1 }, { 260, 1 }, { 330, -2 }, { 420, 0 }, { 600, -2 }, { 760, -5 }, { 950, -3 }, { 1300, -6 }, { 1700, -11 }, { 2300, -10 },
        { 3000, -11 }, { 4200, -17 }, { 6000, -24 }, { 9000, -34 }, { 16000, -50 } };
    static const std::vector<Pt> mor = { { 50, -14 }, { 100, -7 }, { 150, -3 }, { 200, 0 }, { 250, 3 }, { 310, 0 }, { 390, -3 }, { 500, 2 }, { 620, -3 }, { 800, 2 }, { 1000, -4 }, { 1400, 0 }, { 1750, -7 },
        { 2300, -9 }, { 2900, -8 }, { 3600, -13 }, { 5000, -19 }, { 7000, -26 }, { 10000, -34 }, { 16000, -46 } };
    static const std::vector<Pt> ikh = { { 30, -8 }, { 50, -3 }, { 85, 1 }, { 125, 2 }, { 170, -1 }, { 230, 1 }, { 330, -2 }, { 480, 0 }, { 700, -5 }, { 1000, -5 }, { 1500, -11 }, { 2200, -14 }, { 3500, -21 }, { 6000, -32 }, { 12000, -48 } };
    static const std::vector<Pt> bowLoud = { { 100, 0 }, { 500, 0 }, { 1200, 3 }, { 2500, 7 }, { 5000, 10 } };
    static const std::vector<Pt> diz = { { 150, -3 }, { 400, 0 }, { 1500, 0 }, { 2400, 2 }, { 3200, 8 }, { 4000, 17 }, { 4800, 22 }, { 5600, 23 }, { 6500, 19 }, { 7600, 11 }, { 9000, 6 }, { 11000, 9 }, { 13000, 6 }, { 16000, -8 } };
    static const std::vector<Pt> dizLoud = { { 1000, 0 }, { 2500, 3 }, { 4500, 9 }, { 7000, 10 }, { 12000, 12 } };
    static const std::vector<Pt> xia = { { 150, 0 }, { 350, 1 }, { 700, 0 }, { 1200, 0 }, { 2000, -1 }, { 3500, -4 }, { 6000, -10 }, { 12000, -22 } };
    static const std::vector<Pt> xiaLoud = { { 500, 0 }, { 1200, 5 }, { 3000, 8 } };
    static const std::vector<Pt> she = { { 100, -8 }, { 200, -2 }, { 400, 1 }, { 700, 2 }, { 1000, 0 }, { 1400, -4 }, { 1900, 0 }, { 2500, 3 }, { 3200, 2 }, { 4200, -4 }, { 5500, -8 }, { 7500, -16 }, { 11000, -26 }, { 16000, -40 } };
    static const std::vector<Pt> sheLoud = { { 400, 0 }, { 1500, 3 }, { 4000, 7 } };
    static const std::vector<Pt> suo = { { 150, -22 }, { 300, -15 }, { 500, -9 }, { 700, -4 }, { 900, 1 }, { 1150, 5 }, { 1400, 4 }, { 1750, -1 }, { 2100, 0 }, { 2600, 6 }, { 3100, 8 }, { 3600, 6 }, { 4300, 1 }, { 5200, -8 },
        { 6500, -18 }, { 9000, -30 }, { 15000, -48 } };
    static const std::vector<Pt> suoLoud = { { 600, 0 }, { 1500, 3 }, { 3000, 7 }, { 6000, 10 } };
    static const std::vector<Pt> gua = { { 100, -4 }, { 200, 0 }, { 400, 2 }, { 650, 3 }, { 900, 0 }, { 1300, -3 }, { 1700, 1 }, { 2200, 3 }, { 2800, 0 }, { 3600, -5 }, { 5000, -13 }, { 8000, -26 }, { 14000, -44 } };
    static const std::vector<Pt> guaLoud = { { 500, 0 }, { 1500, 4 }, { 4000, 9 } };
    static const std::vector<Pt> lim = { { 150, -2 }, { 400, 0 }, { 1200, 1 }, { 2000, 0 }, { 3000, 1 }, { 4500, 5 }, { 6000, 5 }, { 8000, -2 }, { 12000, -12 } };
    static const std::vector<Pt> eve = { { 60, -6 }, { 120, 0 }, { 250, 3 }, { 420, 4 }, { 650, 1 }, { 900, -3 }, { 1300, -5 }, { 1900, -9 }, { 3000, -16 }, { 5000, -26 }, { 10000, -44 } };
    static const std::vector<Pt> eveLoud = { { 300, 0 }, { 900, 5 }, { 2500, 11 } };
    // throat singer, dark vowel: first formant near 450 Hz, a pressed voice with energy around 3 kHz
    static const std::vector<Pt> thr = { { 60, -6 }, { 110, 0 }, { 200, 2 }, { 330, 6 }, { 450, 9 }, { 600, 5 }, { 780, 0 }, { 950, 1 }, { 1150, -3 }, { 1600, -10 }, { 2100, -9 }, { 2600, -3 }, { 3000, 0 }, { 3500, -3 }, { 4300, -11 }, { 6000, -20 }, { 12000, -40 } };
    static const std::vector<Pt> thrLoud = { { 300, 0 }, { 1000, 3 }, { 3000, 8 } };
    // long song, open "a" moving to "o": 700, 1150 Hz and a strong singer's band near 3 kHz
    static const std::vector<Pt> lon = { { 100, -5 }, { 250, 0 }, { 420, 3 }, { 600, 7 }, { 760, 8 }, { 930, 4 }, { 1130, 7 }, { 1350, 1 }, { 1700, -7 }, { 2200, -4 }, { 2700, 5 }, { 3100, 8 }, { 3500, 5 }, { 4200, -5 }, { 5500, -12 }, { 8000, -22 }, { 14000, -40 } };

    // ---- choirs: the colour comes from the vocal tract below, so these have no curve
    static const std::vector<Pt> voiLoud = { { 400, 0 }, { 1200, 2 }, { 2800, 7 }, { 5000, 8 } };
    // ---- the old north
    static const std::vector<Pt> hdg = { { 150, -16 }, { 200, -9 }, { 262, 1 }, { 330, -4 }, { 430, 2.5f }, { 530, 4 }, { 690, -2 }, { 900, 1.5f }, { 1200, -1 }, { 1700, -2 }, { 2200, 2 }, { 2700, 4 }, { 3300, 2 }, { 4000, -2 },
        { 5000, -8 }, { 7000, -16 }, { 12000, -32 }, { 16000, -44 } };
    static const std::vector<Pt> nyc = { { 120, -11 }, { 160, -5 }, { 205, 2 }, { 300, 0 }, { 410, 4 }, { 580, 3 }, { 800, 1 }, { 1100, 0 }, { 1500, -2 }, { 2100, 1 }, { 2700, 0 }, { 3500, -5 }, { 5200, -13 }, { 9000, -27 }, { 16000, -44 } };
    static const std::vector<Pt> tag = { { 60, -11 }, { 110, -3 }, { 175, 1 }, { 260, 2 }, { 380, 0 }, { 520, 1 }, { 700, -3 }, { 950, -1 }, { 1300, -5 }, { 1800, -8 }, { 2500, -10 }, { 3500, -15 }, { 5000, -21 }, { 8000, -31 }, { 16000, -48 } };
    // viol: measured (22 notes), relative to a 1/k source; the far end eased a little, the recording was close and soft
    static const std::vector<Pt> gam = { { 60, -6 }, { 90, -3 }, { 135, -1 }, { 190, 0 }, { 270, 1.5f }, { 390, 2 }, { 460, 1.5f }, { 540, -3 }, { 640, -9 }, { 800, -12 }, { 1000, -13.5f }, { 1280, -13 }, { 1520, -17 }, { 1810, -23 }, { 2150, -17 },
        { 2600, -19 }, { 3100, -21 }, { 3700, -27 }, { 4300, -30 }, { 5100, -31 }, { 6100, -37 }, { 8600, -48 }, { 14000, -58 } };
    static const std::vector<Pt> wil = { { 200, -3 }, { 500, 0 }, { 1200, 1 }, { 2400, 0 }, { 3600, -3 }, { 5200, -7 }, { 8000, -14 }, { 14000, -28 } };
    static const std::vector<Pt> goa = { { 150, -6 }, { 300, 0 }, { 480, 3 }, { 700, 3 }, { 1000, 0 }, { 1400, -3 }, { 2000, -7 }, { 3000, -14 }, { 5000, -25 }, { 10000, -44 } };
    static const std::vector<Pt> lur = { { 120, -9 }, { 250, -2 }, { 450, 2 }, { 700, 4 }, { 1000, 3 }, { 1400, 2 }, { 1900, 0 }, { 2600, -3 }, { 3600, -8 }, { 5200, -17 }, { 8000, -29 }, { 14000, -46 } };
    static const std::vector<Pt> lurLoud = { { 300, 0 }, { 900, 6 }, { 2000, 12 }, { 5000, 17 } };
    // ---- india
    static const std::vector<Pt> srg = { { 90, -17 }, { 140, -11 }, { 220, -4 }, { 300, 0 }, { 400, 3 }, { 540, 4 }, { 700, 1 }, { 900, 3 }, { 1150, 4.5f }, { 1450, 0 }, { 1800, -3 }, { 2300, 1 }, { 2900, 2 }, { 3500, -3 }, { 5000, -11 }, { 8000, -23 }, { 15000, -44 } };
    static const std::vector<Pt> esr = { { 60, -9 }, { 110, -3 }, { 180, 0 }, { 270, 2 }, { 380, 3 }, { 540, 1 }, { 760, 1 }, { 1000, 0 }, { 1300, -3 }, { 1800, -7 }, { 2400, -5 }, { 3100, -7 }, { 4200, -14 }, { 6500, -25 }, { 14000, -46 } };
    static const std::vector<Pt> ban = { { 150, -1 }, { 350, 1 }, { 700, 1 }, { 1200, 0 }, { 2000, -2 }, { 3000, -3 }, { 4500, -6 }, { 7000, -12 }, { 14000, -28 } };
    // shehnai: measured; one strong band near 1.6 kHz, little above 2.5 kHz
    static const std::vector<Pt> shn = { { 150, -21 }, { 250, -15 }, { 400, -10 }, { 600, -8 }, { 850, -4 }, { 1100, -1 }, { 1350, 2 }, { 1600, 7 }, { 1800, 7 }, { 2100, 0 }, { 2500, -8 }, { 3100, -12 }, { 3700, -16 }, { 4700, -23 }, { 6500, -34 }, { 10000, -44 } };
    // harmonium: measured (seven notes, two sets of reeds): even up to 2.5 kHz, then falling
    static const std::vector<Pt> har = { { 90, -10 }, { 160, -5 }, { 230, -2 }, { 330, -7 }, { 450, -1 }, { 560, 2.5f }, { 760, 2.5f }, { 900, 0 }, { 1080, 0 }, { 1300, -3 }, { 1550, -1 }, { 1810, -5 }, { 2150, -2 }, { 2560, -3 }, { 3050, -7 }, { 3620, -11 },
        { 4300, -14 }, { 5100, -16 }, { 6100, -21 }, { 7250, -33 }, { 10000, -45 } };
    // ---- the middle east
    static const std::vector<Pt> ney = { { 150, -9 }, { 260, -5 }, { 420, 0 }, { 650, 3 }, { 950, 3 }, { 1300, 1 }, { 1800, 0 }, { 2600, -2 }, { 3800, -6 }, { 6000, -12 }, { 12000, -26 } };
    // duduk: the fundamental always leads; low notes have a strong third harmonic and a weak second, high ones the
    // reverse, and there is almost nothing further up (Maugeais and Dalmont 2024)
    static const std::vector<Pt> dud = { { 90, -4 }, { 180, 0 }, { 300, 1 }, { 440, 0 }, { 560, 3 }, { 680, 1 }, { 800, 0 }, { 1000, -4 }, { 1300, -9 }, { 1800, -15 }, { 2600, -21 }, { 3600, -26 }, { 5500, -36 }, { 11000, -52 } };
    static const std::vector<Pt> dudLoud = { { 400, 0 }, { 700, 6 }, { 1500, 9 }, { 4000, 12 } };
    static const std::vector<Pt> zur = { { 200, -20 }, { 400, -12 }, { 650, -6 }, { 900, 0 }, { 1200, 4 }, { 1500, 6 }, { 1900, 5 }, { 2400, 2 }, { 2900, 6 }, { 3500, 7 }, { 4200, 2 }, { 5200, -6 }, { 7000, -18 }, { 11000, -36 } };
    static const std::vector<Pt> kem = { { 130, -13 }, { 200, -6 }, { 290, 0 }, { 400, 4 }, { 540, 3 }, { 720, 0 }, { 900, 3 }, { 1150, 1 }, { 1500, -4 }, { 2000, -1 }, { 2500, 0 }, { 3100, -5 }, { 4200, -12 }, { 6500, -23 }, { 14000, -45 } };
    static const std::vector<Pt> kmc = { { 110, -14 }, { 180, -6 }, { 260, 0 }, { 360, 3 }, { 480, 4 }, { 640, 1 }, { 830, 2 }, { 1050, -2 }, { 1400, 0 }, { 1900, -5 }, { 2600, -4 }, { 3300, -7 }, { 4600, -15 }, { 7000, -26 }, { 14000, -46 } };
    static const std::vector<Pt> yay = { { 50, -7 }, { 90, 0 }, { 150, 2 }, { 230, 3 }, { 330, 0 }, { 470, 2 }, { 650, -2 }, { 900, 0 }, { 1300, -4 }, { 1800, -5 }, { 2500, -9 }, { 3500, -14 }, { 5000, -21 }, { 9000, -36 }, { 16000, -50 } };
    // ---- ireland. Fiddle, highland chanter and accordion: measured from recordings of single notes, relative to a 1/k source
    static const std::vector<Pt> fid = { { 150, -20 }, { 185, -8 }, { 200, 2 }, { 270, 4.5f }, { 330, 1.5f }, { 390, -2 }, { 455, 1 }, { 540, -2.5f }, { 640, -5 }, { 760, -6 }, { 905, -7 }, { 1076, -5.5f }, { 1280, -3 }, { 1520, -6.5f }, { 1810, -7 }, { 2150, -7 },
        { 2560, -8 }, { 3050, -10 }, { 3620, -13 }, { 4300, -18 }, { 5120, -25 }, { 6100, -33 }, { 8600, -46 }, { 14000, -62 } };
    static const std::vector<Pt> irf = { { 200, -4 }, { 400, 0 }, { 700, 2 }, { 1100, 2 }, { 1500, 0 }, { 1900, -6 }, { 2600, -11 }, { 3600, -16 }, { 5200, -23 }, { 9000, -38 } };   // tone holes cut off near 1.5 kHz
    static const std::vector<Pt> irfLoud = { { 400, 0 }, { 900, 6 }, { 2000, 10 }, { 5000, 11 } };
    static const std::vector<Pt> whi = { { 400, -1 }, { 900, 0 }, { 1800, 0 }, { 3000, -2 }, { 4500, -5 }, { 7000, -11 }, { 12000, -24 } };
    // uilleann chanter: from recorded phrases on a B flat set; everything gathers around 2.4 kHz
    static const std::vector<Pt> uil = { { 250, -14 }, { 450, -11 }, { 650, -10 }, { 850, -9 }, { 1050, -4 }, { 1250, -1 }, { 1450, 0 }, { 1650, -3 }, { 1900, 2 }, { 2150, 5 }, { 2400, 9 }, { 2650, 6 }, { 2900, 3 }, { 3250, -2 }, { 3700, -8 }, { 4500, -14 },
        { 6000, -25 }, { 9000, -42 } };
    static const std::vector<Pt> uilLoud = { { 700, 0 }, { 1500, 3 }, { 3000, 6 }, { 5000, 8 } };
    static const std::vector<Pt> acc = { { 90, -11 }, { 135, -7 }, { 160, -2 }, { 230, 2 }, { 320, 1 }, { 460, -1 }, { 640, -3 }, { 760, -7 }, { 905, -12 }, { 1076, -7 }, { 1280, -3 }, { 1520, -3 }, { 1810, -4 }, { 2150, -8 }, { 2560, -13 }, { 3050, -15 },
        { 3620, -14 }, { 4300, -20 }, { 5120, -22 }, { 7250, -27 }, { 8600, -44 }, { 12000, -62 } };
    static const std::vector<Pt> cto = { { 120, -10 }, { 200, -3 }, { 330, 0 }, { 520, 1 }, { 760, 2 }, { 1050, 3 }, { 1450, 1 }, { 2000, 3 }, { 2700, 4 }, { 3500, 0 }, { 4600, -6 }, { 6200, -14 }, { 9000, -28 }, { 14000, -44 } };
    // ---- korea
    // haegeum: air in the tube near 670 Hz, the wooden front strongest from 1.4 to 1.8 kHz, more at 2 to 4, hardly
    // anything above 5 kHz (Noh, Park and Sung 2007)
    static const std::vector<Pt> hae = { { 150, -18 }, { 260, -10 }, { 400, -5 }, { 520, -1 }, { 660, 4 }, { 800, 0 }, { 1000, -2 }, { 1230, 1 }, { 1450, 6 }, { 1650, 7 }, { 1830, 6 }, { 2050, 1 }, { 2500, 2 }, { 3200, 1 }, { 3800, -2 }, { 4480, -2 }, { 5200, -13 },
        { 7000, -25 }, { 12000, -42 } };
    static const std::vector<Pt> aja = { { 50, -8 }, { 90, -1 }, { 150, 2 }, { 240, 3 }, { 350, 0 }, { 500, 2 }, { 720, -1 }, { 1000, 1 }, { 1400, -1 }, { 1900, -5 }, { 2600, -6 }, { 3500, -11 }, { 5000, -19 }, { 8000, -31 }, { 15000, -48 } };
    // daegeum: measured from the National Gugak Center's single notes; the membrane keeps harmonics from the sixth up alive
    static const std::vector<Pt> dae = { { 200, 1 }, { 400, 1 }, { 700, 0 }, { 1000, -4 }, { 1300, -5 }, { 1700, -9 }, { 2150, -18 }, { 2700, -24 }, { 3200, -25 }, { 3700, -22 }, { 4300, -27 }, { 5200, -27 }, { 6200, -27 }, { 7400, -29 }, { 8700, -31 }, { 10500, -36 }, { 14500, -45 } };
    static const std::vector<Pt> daeLoud = { { 900, 0 }, { 1800, 7 }, { 3000, 17 }, { 4500, 23 }, { 9000, 24 } };
    static const std::vector<Pt> pir = { { 120, -5 }, { 220, 0 }, { 400, 2 }, { 640, 3 }, { 900, 2 }, { 1250, 2 }, { 1700, 4 }, { 2300, 5 }, { 3000, 3 }, { 3800, -1 }, { 5000, -8 }, { 7500, -19 }, { 13000, -40 } };
    static const std::vector<Pt> tae = { { 200, -20 }, { 400, -12 }, { 700, -4 }, { 950, 2 }, { 1250, 5 }, { 1600, 3 }, { 2100, 2 }, { 2700, 7 }, { 3300, 8 }, { 4000, 3 }, { 5000, -5 }, { 6500, -16 }, { 9500, -32 }, { 15000, -48 } };
    // ---- the middle ages
    static const std::vector<Pt> vie = { { 70, -8 }, { 120, -4 }, { 190, 0 }, { 280, 3 }, { 400, 2 }, { 560, 3 }, { 780, 0 }, { 1050, 1 }, { 1400, -2 }, { 1900, -4 }, { 2500, -4 }, { 3200, -9 }, { 4500, -17 }, { 7000, -28 }, { 14000, -48 } };
    static const std::vector<Pt> reb = { { 150, -14 }, { 250, -7 }, { 380, -1 }, { 520, 4 }, { 720, 5 }, { 950, 2 }, { 1250, 3 }, { 1650, 0 }, { 2200, 1 }, { 2900, 0 }, { 3700, -5 }, { 5200, -14 }, { 8000, -27 }, { 15000, -46 } };
    static const std::vector<Pt> hur = { { 60, -9 }, { 110, -4 }, { 180, 0 }, { 280, 2 }, { 430, 3 }, { 620, 2 }, { 880, 3 }, { 1250, 3 }, { 1700, 2 }, { 2300, 4 }, { 3000, 3 }, { 3800, -2 }, { 5200, -10 }, { 8000, -23 }, { 15000, -44 } };
    // recorder: measured (alto and tenor); nearly a pure tone, the few harmonics that are there are odd
    static const std::vector<Pt> rec = { { 250, 0 }, { 700, -1 }, { 1000, -4 }, { 1500, -8 }, { 2000, -7 }, { 2600, -6 }, { 3200, -4 }, { 3800, -7 }, { 4600, -11 }, { 5300, -11 }, { 6300, -19 }, { 7500, -23 }, { 9000, -34 }, { 13000, -46 } };
    static const std::vector<Pt> sha = { { 150, -18 }, { 300, -12 }, { 480, -7 }, { 700, -1 }, { 950, 3 }, { 1250, 4 }, { 1600, 2 }, { 2100, 1 }, { 2700, 4 }, { 3300, 4 }, { 4100, 1 }, { 5000, -5 }, { 6200, -18 }, { 9000, -36 }, { 15000, -56 } };   // falls fast above 5 kHz
    static const std::vector<Pt> cru = { { 80, -5 }, { 200, 0 }, { 700, 0 }, { 1500, 1 }, { 3000, 2 }, { 5500, 1 }, { 8000, -2 }, { 10000, -5 }, { 14000, -16 } };   // still strong near 10 kHz (Campbell and Parks)
    static const std::vector<Pt> bag = { { 90, -10 }, { 160, -7 }, { 270, -6 }, { 380, -4 }, { 460, -1 }, { 640, 0 }, { 900, -2 }, { 1076, 2 }, { 1520, 2 }, { 2150, 1 }, { 2560, -3 }, { 3620, -4 }, { 4300, -9 }, { 5120, -11 }, { 6100, -18 }, { 7250, -22 }, { 8600, -38 }, { 12000, -56 } };
    static const std::vector<Pt> por = { { 150, 0 }, { 400, 1 }, { 900, 1 }, { 1800, -1 }, { 3000, -5 }, { 5000, -12 }, { 9000, -26 } };

    // ---- parlour and early electric. An old loudspeaker: nothing below 100 Hz, a hump, nothing much above 5 kHz
    static const std::vector<Pt> spk = { { 40, -24 }, { 80, -10 }, { 140, -3 }, { 260, 0 }, { 600, 2 }, { 1200, 2 }, { 2200, 1 }, { 3500, -3 }, { 5200, -10 }, { 8000, -22 }, { 14000, -40 } };
    static const std::vector<Pt> spkOld = { { 40, -26 }, { 90, -10 }, { 160, -3 }, { 300, 0 }, { 550, 3 }, { 900, 3 }, { 1500, 0 }, { 2300, -5 }, { 3500, -13 }, { 5500, -26 }, { 10000, -48 } };
    static const std::vector<Pt> stm = { { 50, -15 }, { 110, -8 }, { 220, -3 }, { 440, 0 }, { 1000, 1 }, { 2500, 1 }, { 4500, -2 }, { 7000, -8 }, { 10000, -17 }, { 15000, -34 } };
    static const std::vector<Pt> pureLoud = { { 300, 0 }, { 1000, 2 }, { 4000, 5 } };
    // ---- the carpathians
    static const std::vector<Pt> vil = { { 150, -18 }, { 190, -7 }, { 262, 3 }, { 340, 1 }, { 455, 1 }, { 540, -1 }, { 700, -3 }, { 900, -1 }, { 1150, 1 }, { 1500, 0 }, { 1900, 1 }, { 2400, 3 }, { 3000, 2 }, { 3700, -2 }, { 4600, -9 }, { 6200, -18 }, { 9000, -32 }, { 15000, -52 } };
    static const std::vector<Pt> kon = { { 90, -12 }, { 130, -5 }, { 200, 1 }, { 300, 3 }, { 430, 1 }, { 600, 3 }, { 850, 1 }, { 1150, 2 }, { 1600, 0 }, { 2100, -1 }, { 2800, -2 }, { 3600, -8 }, { 5000, -17 }, { 8000, -30 }, { 15000, -50 } };
    static const std::vector<Pt> bsy = { { 45, -9 }, { 75, -2 }, { 115, 2 }, { 170, 2 }, { 250, 0 }, { 360, 2 }, { 520, 0 }, { 750, -1 }, { 1050, -2 }, { 1500, -5 }, { 2100, -8 }, { 3000, -14 }, { 4500, -22 }, { 8000, -36 }, { 15000, -52 } };
    static const std::vector<Pt> kvl = { { 130, -5 }, { 250, 0 }, { 420, 2 }, { 700, 3 }, { 1000, 1 }, { 1500, 2 }, { 2200, 1 }, { 3200, -2 }, { 4800, -8 }, { 8000, -18 }, { 14000, -34 } };
    static const std::vector<Pt> gjd = { { 120, -9 }, { 250, -4 }, { 420, 0 }, { 700, 1 }, { 1050, 3 }, { 1500, 4 }, { 2100, 5 }, { 2700, 3 }, { 3400, 0 }, { 4500, -7 }, { 6000, -15 }, { 9000, -32 }, { 15000, -54 } };

    // ---- solo players of the symphony orchestra, measured with Learn.cpp from the CC0 recordings of the VSCO 2 Community
    // Edition (viola and cello from its sections), relative to a 1/k source; louder is brighter by as much as was measured there
    static const std::vector<Pt> sViolin = { { 65, -21.3f }, { 220, -10.8f }, { 262, -5.2f }, { 311, -2.8f }, { 370, -2.2f }, { 440, 1 }, { 523, 5.9f }, { 740, 0.1f }, { 1047, 1.2f }, { 1480, -5.3f }, { 1760, -5.3f }, { 2489, -1.5f }, { 4186, -1.4f }, { 4978, -5.1f }, { 5920, -10.3f }, { 7040, -13.6f }, { 8372, -18.8f }, { 11840, -22.6f }, { 14080, -26.1f } };
    static const std::vector<Pt> sViola = { { 65, -33.5f }, { 131, -27.5f }, { 156, -20.5f }, { 220, -3.1f }, { 262, 1.6f }, { 440, 4.2f }, { 880, -4 }, { 1245, -3.9f }, { 1480, -2.3f }, { 2489, -4.8f }, { 2960, -4 }, { 3520, -8.4f }, { 4186, -10.1f }, { 7040, -21.2f }, { 8372, -25.9f }, { 11840, -27 }, { 14080, -30.7f } };
    static const std::vector<Pt> sCello = { { 65, -1.1f }, { 110, 4.5f }, { 262, 2.4f }, { 311, 5.1f }, { 370, 3.7f }, { 440, -1.2f }, { 523, -2.2f }, { 622, 0.7f }, { 740, 1 }, { 1047, -3.5f }, { 1245, -4.3f }, { 1480, -7.1f }, { 2093, -6.1f }, { 2960, -9.8f }, { 4978, -20.4f }, { 5920, -22 }, { 11840, -36.1f }, { 14080, -42.3f } };
    static const std::vector<Pt> sBass = { { 65, 5.6f }, { 92, 7.8f }, { 110, 10 }, { 131, 6.7f }, { 156, 5 }, { 185, 6.9f }, { 220, 5.1f }, { 262, 0.4f }, { 311, -1.7f }, { 370, 2.5f }, { 440, 3.5f }, { 523, -0.1f }, { 740, -3.6f }, { 880, -2.7f }, { 1047, 2.1f }, { 1245, 0.9f }, { 1480, 1.6f }, { 2093, -11.8f }, { 2489, -10.8f }, { 2960, -15.8f }, { 3520, -18.9f }, { 4978, -21.9f }, { 7040, -21.6f }, { 9956, -29 }, { 11840, -30.9f }, { 14080, -34.4f } };
    static const std::vector<Pt> sFlute = { { 65, -15.6f }, { 523, 2.5f }, { 740, 1.9f }, { 1245, -2 }, { 1760, -3.4f }, { 2093, -5.6f }, { 3520, -19.5f }, { 7040, -32.7f }, { 11840, -38.7f }, { 14080, -42.1f } };
    static const std::vector<Pt> sOboe = { { 65, -23.4f }, { 262, -11.4f }, { 311, -4.5f }, { 370, -0.7f }, { 440, 0.6f }, { 740, 0.4f }, { 880, 1.7f }, { 1047, 5.8f }, { 1245, 8.2f }, { 1480, 6.5f }, { 2093, -9 }, { 2489, -11.1f }, { 3520, -9.7f }, { 4186, -10.4f }, { 5920, -20.9f }, { 7040, -30 }, { 9956, -35.4f }, { 11840, -33.1f }, { 14080, -33.3f } };
    static const std::vector<Pt> sOboeL = { { 300, 0 }, { 561, 0 }, { 1273, 7.4f }, { 2510, 7.4f }, { 4950, 7.4f }, { 9899, 7.4f } };
    static const std::vector<Pt> sClarinet = { { 65, -16.3f }, { 185, -6.7f }, { 311, 5.5f }, { 370, 7 }, { 440, 6 }, { 523, 2.8f }, { 740, -6.7f }, { 880, -7.9f }, { 1047, -5.6f }, { 1245, -0.6f }, { 1480, -2.9f }, { 2093, -11.3f }, { 2489, -11.2f }, { 3520, -14.5f }, { 4978, -21.1f }, { 7040, -31.5f }, { 9956, -36.4f }, { 11840, -34.7f }, { 14080, -35.4f } };
    static const std::vector<Pt> sClarinetL = { { 300, 0 }, { 561, 0 }, { 1273, 9.8f }, { 2510, 19.4f }, { 4950, 19.4f }, { 9899, 19.4f } };
    static const std::vector<Pt> sBassoon = { { 65, -38.5f }, { 78, -25.2f }, { 92, -15 }, { 110, -10.2f }, { 156, -6.8f }, { 220, -6.8f }, { 311, -2.2f }, { 440, 5.2f }, { 523, 7.3f }, { 622, 6.9f }, { 740, 4.1f }, { 880, -0.5f }, { 1047, -7.5f }, { 1245, -10.6f }, { 1480, -16.5f }, { 2093, -23.3f }, { 2489, -30.6f }, { 4186, -34.3f }, { 4978, -40.1f }, { 5920, -43.3f }, { 8372, -40 }, { 9956, -40.6f }, { 14080, -52.4f } };
    static const std::vector<Pt> sBassoonL = { { 300, 0 }, { 561, 0 }, { 1273, 5.2f }, { 2510, 12.8f }, { 4950, 12.8f }, { 9899, 12.8f } };
    static const std::vector<Pt> sHorn = { { 65, -45.9f }, { 110, -41.4f }, { 156, -18.8f }, { 220, -3.1f }, { 262, 0.8f }, { 370, 2.3f }, { 440, 6.3f }, { 523, 8.6f }, { 622, 5.4f }, { 880, -5 }, { 1245, -11.8f }, { 1480, -17 }, { 2093, -23.8f }, { 2960, -33.3f }, { 4186, -39.7f }, { 5920, -48.7f }, { 9956, -59.3f }, { 14080, -64.3f } };
    static const std::vector<Pt> sHornL = { { 300, 0 }, { 561, 0 }, { 1273, 10.7f }, { 2510, 13.5f }, { 4950, 13.5f }, { 9899, 13.5f } };
    static const std::vector<Pt> sTrumpet = { { 65, -15.4f }, { 311, -1.3f }, { 1047, 0.8f }, { 1245, 2.4f }, { 1480, 1.4f }, { 2489, -7.4f }, { 2960, -9 }, { 4186, -17.4f }, { 4978, -22.7f }, { 8372, -31.4f }, { 14080, -46.6f } };
    static const std::vector<Pt> sTrumpetL = { { 300, 0 }, { 561, 0 }, { 1273, 8 }, { 2510, 18.2f }, { 4950, 22 }, { 9899, 22 } };
    static const std::vector<Pt> sTrombone = { { 65, -14.8f }, { 78, -12.7f }, { 110, -12.1f }, { 311, -1.8f }, { 370, 2.3f }, { 440, 3 }, { 523, 1.2f }, { 622, 3.8f }, { 740, 3.8f }, { 1047, -1.7f }, { 1245, -7.5f }, { 1760, -13.1f }, { 2093, -18.7f }, { 2960, -25.8f }, { 4186, -31.6f }, { 7040, -45.5f }, { 9956, -49.9f }, { 14080, -56.2f } };
    static const std::vector<Pt> sTromboneL = { { 300, 0 }, { 561, 0 }, { 1273, 14.2f }, { 2510, 18.3f }, { 4950, 18.3f }, { 9899, 18.3f } };
    static const std::vector<Pt> sTuba = { { 65, -15.6f }, { 78, -7.6f }, { 92, -1.7f }, { 110, 1.8f }, { 156, 3.8f }, { 185, 8 }, { 220, 9.7f }, { 311, 4.4f }, { 370, 4.7f }, { 440, 6.4f }, { 523, 6.2f }, { 740, -1.1f }, { 880, -7.3f }, { 1047, -11.5f }, { 1245, -12.3f }, { 2093, -23.5f }, { 5920, -36.1f }, { 11840, -42.3f }, { 14080, -45.3f } };
    static const std::vector<Pt> sTubaL = { { 300, 0 }, { 561, 0 }, { 1273, 11.2f }, { 2510, 13.9f }, { 4950, 13.9f }, { 9899, 13.9f } };
    static const std::vector<Pt> strLoud = { { 100, 0 }, { 600, 0 }, { 1300, 2.5f }, { 2500, 6 }, { 5000, 9 } };

    static const std::array<Def, kInstruments> d = { {
        // name, kind, family, ornaments, top | level | tilt soft even beta ripple | noise: colour, dB against it, size | vib: cents hz var am delay | attack glide scoop rough breaths | curves
        { "Symphonic", K_ORCH, STRINGS, O_PLAIN, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 24, 5.5f, 0, 0, 1, 1, 1, 0, 0, 1, {}, {} },
        { "Gaohu", K_BOWED, STRINGS, O_HUQIN, 127, -1.5f, -5.6f, 3.0f, 0, 0.085f, 7.5f, air::HUQIN, 0, 1.1f, 70.0f, 4.7f, 0.35f, 0.6f, 0.45f, 0.8f, 1.4f, 0.42f, 2.4f, 1, hu, huLoud, 0, -1, 0, 1, 0, 0, 0, 0, 0, 0, 0.13f, 0 },
        { "Erhu", K_BOWED, STRINGS, O_HUQIN, 127, -1.5f, -6.0f, 3.2f, 0, 0.09f, 7.5f, air::HUQIN, 0, 1, 76.0f, 4.4f, 0.35f, 0.6f, 0.45f, 0.9f, 1.5f, 0.45f, 2.4f, 1, hu, huLoud, 0, -1, 0, 1, 0, 0, 0, 0, 0, 0, 0.13f, 0 },
        { "Zhonghu", K_BOWED, STRINGS, O_HUQIN, 127, -1.0f, -6.2f, 3.2f, 0, 0.095f, 7.0f, air::HUQIN, 0, 0.8f, 62.0f, 4.1f, 0.35f, 0.5f, 0.55f, 1.05f, 1.45f, 0.40f, 2.4f, 1, hu, huLoud, 0, -1, 0, 1, 0, 0, 0, 0, 0, 0, 0.13f, 0 },
        { "Gehu", K_BOWED, STRINGS, O_HUQIN, 127, 3.0f, -6.2f, 3.0f, 0, 0.11f, 5.5f, air::HUQIN, -1, 0.6f, 42, 5.2f, 0.3f, 0.4f, 1.0f, 1.1f, 1.15f, 0.4f, 1.8f, 1, geh, bowLoud },
        { "Pipa", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 26, 5.8f, 0.4f, 0, 1.0f, 1, 1, 0.3f, 0, 0, {}, {} },
        { "Guzheng", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 50, 5.4f, 0.6f, 0, 1.2f, 1, 1, 0.5f, 0, 0, {}, {} },
        { "Ruan", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 20, 5.4f, 0.4f, 0, 1.0f, 1, 1, 0.2f, 0, 0, {}, {} },
        { "Dizi", K_FLUTE, WINDS, O_FLUTE, 127, 1.5f, -11.5f, 3.6f, -6.5f, 0, 3.0f, air::FLUTE, 1, 1.3f, 34.0f, 5.7f, 0.5f, 3.0f, 0.8f, 0.5f, 0.8f, 0.15f, 2.0f, 1, diz, dizLoud, 0, -1, 0, 1, 0, 0, 0, 0, 0, 0, 0.2f, 0.4f },
        { "Xiao", K_FLUTE, WINDS, O_FLUTE, 127, 1.7f, -13.0f, 4.0f, -4.0f, 0, 2.5f, air::FLUTE, 5, 0.85f, 29.0f, 4.3f, 0.45f, 4.5f, 0.9f, 1.2f, 1.6f, 0.55f, 2.6f, 1, xia, xiaLoud, 0, -1, 0, 1, 0, 0, 0, 0, 0, 0, 0.2f, 0.1f },
        { "Sheng", K_FREEREED, WINDS, O_PLAIN, 127, 2.5f, -5.4f, 2.4f, 0, 0, 4.5f, air::FREEREED, 1, 1.2f, 1.5f, 5.0f, 0.2f, 0.8f, 1.5f, 0.9f, 0.35f, 0, 0.7f, 0.9f, she, sheLoud },
        { "Suona", K_REED, WINDS, O_REED, 127, 2.0f, -4.0f, 3.4f, 0, 0, 3.0f, air::REED, 1, 1.2f, 46.0f, 4.7f, 0.6f, 1.5f, 0.7f, 0.35f, 1.3f, 0.8f, 2.2f, 0.4f, suo, suoLoud, 0, -1, 0, 1, 0, 0, 0, 0, 0, 0, 0.3f, 0.5f },
        { "Guan", K_REED, WINDS, O_REED, 127, 4.0f, -5.6f, 3.0f, -9.0f, 0, 3.0f, air::REED, 2, 0.8f, 52.0f, 4.1f, 0.55f, 1.5f, 0.8f, 0.7f, 1.7f, 0.85f, 2.6f, 0.8f, gua, guaLoud, 0, -1, 0, 1, 0, 0, 0, 0, 0, 0, 0.25f, 0.5f },
        { "Morin khuur", K_BOWED, STRINGS, O_STEPPE, 127, 0.5f, -6.4f, 2.8f, 0, 0.12f, 7.0f, air::HUQIN, 3, 0.7f, 42, 5.3f, 0.5f, 0.8f, 1.0f, 0.95f, 1.35f, 0.6f, 4.6f, 1.2f, mor, bowLoud },
        { "Ikh khuur", K_BOWED, STRINGS, O_STEPPE, 127, 3.0f, -6.4f, 2.6f, 0, 0.13f, 5.5f, air::HUQIN, 3, 0.45f, 26, 4.8f, 0.3f, 0.6f, 1.2f, 1.15f, 1.1f, 0.3f, 3.6f, 1.2f, ikh, bowLoud },
        { "Yatga", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 46, 5.2f, 0.6f, 0, 1.2f, 1, 1, 0.5f, 0, 0, {}, {} },
        { "Limbe", K_FLUTE, WINDS, O_STEPPE, 127, 1.0f, -10.5f, 3.6f, -2.5f, 0, 2.5f, air::FLUTE, 3, 1.2f, 36, 5.0f, 0.5f, 4.0f, 0.7f, 0.7f, 1.4f, 0.6f, 2.6f, 0, lim, dizLoud },
        { "Ever buree", K_REED, WINDS, O_REED, 76, 5.0f, -6.5f, 3.4f, -3.0f, 0, 2.5f, air::REED, 0, 0.5f, 28, 5.0f, 0.4f, 1.5f, 1.0f, 0.9f, 1.4f, 0.5f, 2.0f, 0.8f, eve, eveLoud },
        { "Throat singers", K_VOICE, WINDS, O_VOICE, 64, 6.5f, -7.5f, 1.6f, 0, 0, 2.5f, air::VOICE, 1, 0.8f, 12, 5.0f, 0.4f, 0.8f, 1.5f, 1.3f, 1.8f, 0.5f, 5.5f, 0.8f, thr, thrLoud },
        { "Long song", K_VOICE, WINDS, O_VOICE, 84, 5.0f, -7.8f, 2.6f, 0, 0, 2.0f, air::VOICE, 1, 1, 140, 5.1f, 0.4f, 3.2f, 1.0f, 1.1f, 2.0f, 0.8f, 5.0f, 0.8f, lon, thrLoud },
        // choirs: tract picks the vocal tract
        { "Sopranos", K_VOICE, WINDS, O_PLAIN, 81, 2.0f, -4.3f, 3.4f, 0, 0, 1.2f, air::VOICE, 3, 1.15f, 32, 5.1f, 0.5f, 0, 0.9f, 1.15f, 1.35f, 0.10f, 5.0f, 1.0f, {}, voiLoud, 59, 0, 0, 1.5f, 0, 0, 0, 0, 0, 0, 0.13f, 0 },
        { "Altos", K_VOICE, WINDS, O_PLAIN, 74, 1.0f, -3.9f, 3.2f, 0, 0, 1.2f, air::VOICE, 2, 1.05f, 30, 5.0f, 0.5f, 0, 0.95f, 1.15f, 1.35f, 0.10f, 5.0f, 1.0f, {}, voiLoud, 53, 1, 0, 1.5f, 0, 0, 0, 0, 0, 0, 0.13f, 0 },
        { "Tenors", K_VOICE, WINDS, O_PLAIN, 69, -1.0f, -4.3f, 3.2f, 0, 0, 1.2f, air::VOICE, 1, 0.9f, 30, 5.0f, 0.5f, 0, 1.0f, 1.1f, 1.35f, 0.12f, 5.5f, 1.0f, {}, voiLoud, 46, 2, 0, 1.4f, 0, 0, 0, 0, 0, 0, 0.13f, 0 },
        { "Basses", K_VOICE, WINDS, O_PLAIN, 62, -1.5f, -5.2f, 2.8f, 0, 0, 1.2f, air::VOICE, 0, 0.85f, 26, 4.8f, 0.5f, 0, 1.1f, 1.2f, 1.3f, 0.10f, 5.5f, 1.0f, {}, voiLoud, 38, 3, 0, 1.4f, 0, 0, 0, 0, 0, 0, 0.13f, 0 },
        { "Trebles", K_VOICE, WINDS, O_PLAIN, 81, 2.0f, -6.1f, 3.4f, 0, 0, 1.2f, air::VOICE, 5, 1.25f, 9, 5.6f, 0.3f, 0, 1.2f, 1.1f, 1.2f, 0.08f, 5.5f, 1.1f, {}, voiLoud, 57, 4, 0, 1.6f },
        { "Balkan voices", K_VOICE, WINDS, O_BALKAN, 76, 0.5f, -4.6f, 2.2f, 0, 0, 1.4f, air::VOICE, -3, 1.05f, 7, 5.6f, 0.4f, 0, 1.4f, 0.75f, 1.0f, 0.55f, 6.0f, 1.0f, {}, voiLoud, 53, 5, 0, 1.1f },
        // the old north
        { "Hardanger fiddle", K_BOWED, STRINGS, O_NORDIC, 127, 0.5f, -5.7f, 2.8f, 0, 0.09f, 6.5f, air::VIOLIN, 1, 1, 12, 5.6f, 0.5f, 0.3f, 1.3f, 0.8f, 0.9f, 0.35f, 2.2f, 1.2f, hdg, bowLoud, 0, -1, 1.0f, 1 },
        { "Nyckelharpa", K_BOWED, STRINGS, O_NORDIC, 127, 1.0f, -6.0f, 2.8f, 0, 0.10f, 6.0f, air::VIOLIN, 1, 0.85f, 8, 5.3f, 0.5f, 0.3f, 1.4f, 0.85f, 0.45f, 0.10f, 1.8f, 1.1f, nyc, bowLoud, 0, -1, 1.2f, 1 },
        { "Tagelharpa", K_BOWED, STRINGS, O_STEPPE, 127, 1.5f, -6.0f, 2.4f, 0, 0.14f, 7.0f, air::HUQIN, 5, 0.65f, 10, 4.8f, 0.5f, 0.4f, 1.4f, 1.0f, 1.2f, 0.45f, 5.6f, 1.3f, tag, bowLoud, 0, -1, 0.15f, 1 },
        { "Viola da gamba", K_BOWED, STRINGS, O_PLAIN, 127, 2.0f, -6.0f, 2.8f, 0, 0.10f, 5.5f, air::GAMBA, 0, 1, 11, 5.1f, 0.4f, 0.4f, 1.3f, 1.05f, 0.9f, 0.10f, 2.0f, 1.0f, gam, bowLoud, 0, -1, 0.3f, 1 },
        { "Willow flute", K_FLUTE, WINDS, O_NORDIC, 127, 1.5f, -10.0f, 3.6f, -2.0f, 0, 2.5f, air::FLUTE, 4, 1.2f, 8, 5.0f, 0.5f, 2.0f, 1.2f, 0.6f, 0.5f, 0.30f, 2.8f, 1.0f, wil, dizLoud, 0, -1, 0, 1 },
        { "Goat horn", K_REED, WINDS, O_NORDIC, 81, 6.0f, -7.0f, 3.2f, -1.0f, 0, 2.5f, air::REED, 3, 0.6f, 12, 5.0f, 0.4f, 1.0f, 1.2f, 0.9f, 1.1f, 0.45f, 3.2f, 0.9f, goa, guaLoud, 0, -1, 0, 1 },
        { "Lur", K_REED, WINDS, O_NORDIC, 79, 7.0f, -6.5f, 3.4f, 0, 0, 2.5f, air::TROMBONE, 0, 1.1f, 8, 5.0f, 0.4f, 0.8f, 1.3f, 0.9f, 0.7f, 0.40f, 2.8f, 0.8f, lur, lurLoud, 0, -1, 0, 1 },
        { "Kantele", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 6, 5.0f, 0.4f, 0, 1.2f, 1, 1, 0, 0, 0, {}, {}, 0, -1, 0.5f, 1 },
        // india
        { "Sarangi", K_BOWED, STRINGS, O_INDIAN, 127, 0.5f, -5.6f, 3.0f, 0, 0.11f, 7.5f, air::HUQIN, 0, 0.85f, 34, 5.4f, 0.6f, 0.6f, 1.1f, 0.95f, 2.1f, 0.90f, 3.0f, 1.0f, srg, bowLoud, 0, -1, 1.4f, 1 },
        { "Esraj", K_BOWED, STRINGS, O_INDIAN, 127, 1.5f, -6.2f, 3.0f, 0, 0.12f, 6.5f, air::HUQIN, 0, 0.75f, 26, 5.2f, 0.5f, 0.5f, 1.1f, 1.05f, 1.7f, 0.70f, 2.6f, 1.0f, esr, bowLoud, 0, -1, 1.1f, 1 },
        { "Bansuri", K_FLUTE, WINDS, O_INDIAN, 127, 2.0f, -12.0f, 4.0f, -2.5f, 0, 2.5f, air::FLUTE, 5, 0.8f, 24, 5.0f, 0.5f, 3.5f, 1.0f, 0.95f, 2.4f, 0.80f, 2.8f, 1.0f, ban, xiaLoud, 0, -1, 0, 1 },
        { "Shehnai", K_REED, WINDS, O_INDIAN, 127, 2.5f, -4.2f, 3.0f, 0, 0, 3.0f, air::REED, 0, 1.1f, 30, 5.6f, 0.5f, 1.2f, 0.9f, 0.45f, 1.9f, 0.80f, 2.8f, 0.4f, shn, suoLoud, 0, -1, 0, 1 },
        { "Harmonium", K_FREEREED, WINDS, O_PLAIN, 127, 3.0f, -4.5f, 1.8f, 2.0f, 0, 5.0f, air::FREEREED, 0, 0.9f, 1.0f, 5.0f, 0.2f, 0.4f, 1.5f, 0.8f, 0.25f, 0, 0.6f, 0.5f, har, sheLoud, 0, -1, 0, 1.3f },
        { "Sitar", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 38, 5.2f, 0.6f, 0, 1.2f, 1, 1.4f, 0.4f, 0, 0, {}, {}, 0, -1, 1.0f, 1 },
        { "Sarod", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 22, 5.2f, 0.5f, 0, 1.2f, 1, 1.6f, 0.5f, 0, 0, {}, {}, 0, -1, 0.9f, 1 },
        { "Tanpura", K_PLUCKED, STRINGS, O_PLAIN, 60, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 0, 5.0f, 0, 0, 1.0f, 1, 1, 0, 0, 0, {}, {}, 45, -1, 0, 0.35f },
        // the middle east
        { "Ney", K_FLUTE, WINDS, O_MAQAM, 127, 1.5f, -9.0f, 3.8f, 0, 0, 3.0f, air::FLUTE, 9, 0.75f, 26, 5.2f, 0.5f, 4.0f, 0.9f, 1.05f, 1.6f, 0.65f, 3.6f, 1.0f, ney, xiaLoud, 0, -1, 0, 1 },
        { "Duduk", K_REED, WINDS, O_MAQAM, 79, 7.5f, -6.0f, 3.0f, -9.0f, 0, 1.6f, air::REED, 4, 0.6f, 40, 4.9f, 0.5f, 1.8f, 0.9f, 1.0f, 1.6f, 0.75f, 2.6f, 0.7f, dud, dudLoud, 0, -1, 0, 1 },
        { "Zurna", K_REED, WINDS, O_REED, 127, 2.5f, -3.8f, 2.6f, 0, 0, 3.0f, air::REED, 0, 1.2f, 26, 5.6f, 0.5f, 1.0f, 1.0f, 0.3f, 1.0f, 0.55f, 3.0f, 0.2f, zur, suoLoud, 0, -1, 0, 1 },
        { "Kemenche", K_BOWED, STRINGS, O_MAQAM, 127, 0.5f, -5.9f, 3.0f, 0, 0.11f, 6.5f, air::HUQIN, 0, 0.85f, 30, 5.5f, 0.6f, 0.6f, 1.0f, 0.95f, 1.6f, 0.75f, 2.8f, 1.0f, kem, bowLoud, 0, -1, 0, 1 },
        { "Kamancheh", K_BOWED, STRINGS, O_MAQAM, 127, 0.5f, -5.9f, 3.0f, 0, 0.12f, 7.0f, air::HUQIN, 2, 0.8f, 26, 5.6f, 0.6f, 0.6f, 1.0f, 0.95f, 1.5f, 0.70f, 3.2f, 1.1f, kmc, bowLoud, 0, -1, 0, 1 },
        { "Yayli tanbur", K_BOWED, STRINGS, O_MAQAM, 127, 2.0f, -6.0f, 2.8f, 0, 0.12f, 6.0f, air::HUQIN, -1, 0.65f, 24, 5.0f, 0.5f, 0.5f, 1.1f, 1.1f, 1.7f, 0.65f, 2.4f, 1.0f, yay, bowLoud, 0, -1, 0.5f, 1 },
        { "Oud", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 26, 5.4f, 0.5f, 0, 1.0f, 1, 1.2f, 0.45f, 0, 0, {}, {}, 0, -1, 0, 1 },
        { "Qanun", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 8, 5.4f, 0.5f, 0, 1.0f, 1, 1, 0.1f, 0, 0, {}, {}, 0, -1, 0.4f, 1 },
        // ireland. After the curves: bottom, tract, ringing, spread, extra on the fundamental, steady loudness, grit, beating reeds
        { "Irish fiddle", K_BOWED, STRINGS, O_IRISH, 127, 2.5f, -5.9f, 2.8f, 0, 0.10f, 6.0f, air::VIOLIN, 1, 1, 11, 5.4f, 0.6f, 0.3f, 1.6f, 0.7f, 0.8f, 0.45f, 2.0f, 1.3f, fid, bowLoud, 0, -1, 0.1f, 1 },
        { "Wooden flute", K_FLUTE, WINDS, O_IRISH, 98, 2.0f, -8.0f, 4.0f, 1.5f, 0, 2.5f, air::FLUTE, 4, 0.75f, 11, 4.9f, 0.5f, 3.0f, 1.5f, 0.6f, 0.45f, 0.35f, 2.2f, 1.0f, irf, irfLoud, 60, -1, 0, 1 },
        { "Tin whistle", K_FLUTE, WINDS, O_IRISH, 98, 2.0f, -8.0f, 2.2f, -2.0f, 0, 2.5f, air::PIPE, 4, 1.6f, 13, 5.2f, 0.5f, 0.8f, 1.5f, 0.35f, 0.35f, 0.35f, 1.7f, 1.1f, whi, dizLoud, 74, -1, 0, 1, 7.0f },
        { "Low whistle", K_FLUTE, WINDS, O_IRISH, 86, 1.5f, -8.5f, 3.0f, -1.0f, 0, 2.5f, air::PIPE, 7, 1, 14, 4.9f, 0.5f, 1.6f, 1.4f, 0.6f, 0.7f, 0.60f, 2.2f, 1.0f, whi, dizLoud, 62, -1, 0, 1, 5.0f },
        { "Uilleann pipes", K_REED, WINDS, O_IRISH, 86, -2.5f, -6.0f, 1.2f, 0, 0, 3.0f, air::REED, -3, 1, 13, 5.4f, 0.6f, 0.2f, 1.7f, 0.3f, 0.25f, 0.40f, 1.4f, 0, uil, uilLoud, 62, -1, 0, 0.4f, 0, 0.9f },
        { "Concertina", K_FREEREED, WINDS, O_IRISH, 127, 1.5f, -5.6f, 2.2f, -1.0f, 0, 4.5f, air::FREEREED, 0, 1.2f, 0, 5.0f, 0, 0, 1.0f, 0.45f, 0.2f, 0, 0.6f, 0.7f, cto, sheLoud, 0, -1, 0, 0.8f, 0, 0.2f },
        { "Button accordion", K_FREEREED, WINDS, O_IRISH, 127, 5.0f, -4.6f, 1.8f, 0, 0, 4.0f, air::FREEREED, 0, 1, 0, 5.0f, 0, 0, 1.0f, 0.5f, 0.2f, 0, 0.6f, 0.6f, acc, sheLoud, 0, -1, 0, 1, 0, 0.15f, 0, 9.0f },
        { "Wire-strung harp", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 0, 5.0f, 0, 0, 1.0f, 1, 1, 0, 0, 0, {}, {}, 0, -1, 0.5f, 0.8f },
        { "Harp", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 0, 5.0f, 0, 0, 1.0f, 1, 1, 0, 0, 0, {}, {}, 0, -1, 0.35f, 0.8f },
        { "Bouzouki", K_PLUCKED, STRINGS, O_IRISH, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 6, 5.4f, 0.5f, 0, 1.2f, 1, 1, 0.1f, 0, 0, {}, {}, 0, -1, 0.15f, 1 },
        { "Tenor banjo", K_PLUCKED, STRINGS, O_IRISH, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 5, 5.4f, 0.5f, 0, 1.2f, 1, 1, 0.1f, 0, 0, {}, {}, 0, -1, 0, 1 },
        { "Sean-nos singer", K_VOICE, WINDS, O_NORDIC, 76, -3.0f, -5.4f, 2.8f, 0, 0, 1.4f, air::VOICE, 2, 1, 6, 5.2f, 0.5f, 0, 1.6f, 0.9f, 1.4f, 0.40f, 5.0f, 1.0f, {}, voiLoud, 52, 6, 0, 1.2f },
        // korea
        { "Haegeum", K_BOWED, STRINGS, O_KOREAN, 127, -1.0f, -5.4f, 2.8f, 0, 0.13f, 7.0f, air::HUQIN, 4, 0.95f, 48.0f, 3.5f, 0.6f, 0.9f, 1.3f, 0.9f, 1.7f, 0.80f, 4.0f, 1.1f, hae, bowLoud, 0, -1, 0, 1, 0, 0, 0, 0, 0, 0, 0.24f, 0.5f },
        { "Ajaeng", K_BOWED, STRINGS, O_KOREAN, 127, -3.0f, -5.6f, 2.4f, 0, 0.12f, 6.5f, air::HUQIN, 6, 0.55f, 26.0f, 4.7f, 0.55f, 0.7f, 1.4f, 1.1f, 1.4f, 0.60f, 5.5f, 1.1f, aja, bowLoud, 0, -1, 0.15f, 1, 0, 0, 0.05f, 0, 0, 0, 0.12f, 0.3f },
        { "Gayageum", K_PLUCKED, STRINGS, O_KOREAN, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 75, 4.5f, 0.5f, 0, 1.3f, 1, 1.4f, 0.5f, 0, 0, {}, {}, 0, -1, 0.2f, 1 },
        { "Geomungo", K_PLUCKED, STRINGS, O_KOREAN, 64, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 70, 4.2f, 0.5f, 0, 1.3f, 1, 1.4f, 0.5f, 0, 0, {}, {}, 34, -1, 0, 1 },
        { "Daegeum", K_FLUTE, WINDS, O_KOREAN, 93, 1.5f, -6.0f, 3.0f, -2.0f, 0, 3.0f, air::FLUTE, 4, 0.75f, 60, 4.6f, 0.5f, 4.0f, 1.4f, 0.9f, 1.3f, 0.70f, 3.0f, 1.0f, dae, daeLoud, 58, -1, 0, 1 },
        { "Danso", K_FLUTE, WINDS, O_KOREAN, 100, 2.5f, -8.5f, 3.0f, -2.0f, 0, 2.5f, air::FLUTE, 5, 1.1f, 40, 4.6f, 0.5f, 3.0f, 1.4f, 0.8f, 1.1f, 0.60f, 2.8f, 1.0f, xia, xiaLoud, 67, -1, 0, 1, 5.0f },
        { "Piri", K_REED, WINDS, O_KOREAN, 82, 3.0f, -5.0f, 2.8f, -7.0f, 0, 3.0f, air::REED, 2, 0.9f, 128.0f, 3.9f, 0.6f, 1.5f, 1.3f, 0.8f, 1.5f, 0.80f, 3.0f, 0.8f, pir, guaLoud, 56, -1, 0, 1, 0, 0, 0, 0, 0, 0, 0.26f, 0.5f },
        { "Taepyeongso", K_REED, WINDS, O_KOREAN, 96, 3.5f, -4.0f, 2.8f, 0, 0, 3.0f, air::REED, 0, 1.2f, 54.0f, 4.4f, 0.5f, 1.2f, 1.1f, 0.4f, 1.3f, 0.75f, 2.8f, 0.4f, tae, suoLoud, 62, -1, 0, 1, 0, 0, 0, 0, 0, 0, 0.2f, 0.7f },
        { "Pansori voice", K_VOICE, WINDS, O_KOREAN, 70, -4.0f, -4.8f, 2.2f, 0, 0, 1.8f, air::VOICE, 7, 0.95f, 100, 4.4f, 0.5f, 0.8f, 1.4f, 0.7f, 1.7f, 0.85f, 9.0f, 1.0f, {}, voiLoud, 43, 7, 0, 1.2f, 0, 0, 0.4f },
        // the middle ages
        { "Vielle", K_BOWED, STRINGS, O_MEDIEVAL, 127, 1.0f, -6.0f, 2.8f, 0, 0.11f, 6.0f, air::VIOLIN, 2, 0.85f, 5, 5.0f, 0.5f, 0.3f, 1.6f, 1.0f, 0.8f, 0.15f, 2.6f, 1.2f, vie, bowLoud, 0, -1, 0.15f, 1 },
        { "Rebec", K_BOWED, STRINGS, O_MEDIEVAL, 127, 0.0f, -5.6f, 2.8f, 0, 0.12f, 6.5f, air::VIOLIN, 3, 0.95f, 6, 5.2f, 0.5f, 0.3f, 1.5f, 0.8f, 0.8f, 0.20f, 2.8f, 1.2f, reb, bowLoud },
        { "Hurdy-gurdy", K_BOWED, STRINGS, O_MEDIEVAL, 86, 0.5f, -5.2f, 1.2f, 0, 0.08f, 6.0f, air::VIOLIN, 0, 0.9f, 4, 5.5f, 0.5f, 0.2f, 1.5f, 0.5f, 0.3f, 0, 3.0f, 0, hur, bowLoud, 55, -1, 0.4f, 0.6f, 0, 0.7f, 0.06f },
        { "Recorder", K_FLUTE, WINDS, O_MEDIEVAL, 98, 2.5f, -6.0f, 2.2f, -11.0f, 0, 3.0f, air::PIPE, 0, 1, 4, 4.6f, 0.5f, 2.0f, 1.6f, 0.4f, 0.3f, 0.10f, 1.6f, 1.1f, rec, sheLoud, 53, -1, 0, 1, 9.0f },
        { "Shawm", K_REED, WINDS, O_MEDIEVAL, 90, 4.5f, -4.4f, 2.4f, 0, 0, 3.5f, air::REED, 0, 1, 9, 5.4f, 0.5f, 1.0f, 1.3f, 0.4f, 0.35f, 0.30f, 2.4f, 0.6f, sha, suoLoud, 48, -1, 0, 1, 0, 0.3f },
        { "Crumhorn", K_REED, WINDS, O_MEDIEVAL, 77, 5.0f, -5.4f, 0.8f, -10.0f, 0, 1.6f, air::REED, -4, 1, 0, 5.0f, 0, 0, 1.0f, 0.35f, 0.25f, 0, 1.4f, 0.8f, cru, {}, 41, -1, 0, 1, 0, 0.85f },
        { "Bagpipe", K_REED, WINDS, O_MEDIEVAL, 81, 1.0f, -5.3f, 0.8f, 0, 0, 3.0f, air::REED, -3, 1, 2, 5.4f, 0.5f, 0, 1.5f, 0.3f, 0.25f, 0, 1.8f, 0, bag, uilLoud, 62, -1, 0, 0.6f, 0, 0.95f },
        { "Portative organ", K_FLUTE, WINDS, O_PLAIN, 127, 6.3f, -8.5f, 0.6f, -3.0f, 0, 6.0f, air::PIPE, -1, 1, 0, 5.0f, 0, 0, 1.0f, 0.35f, 0.2f, 0, 0.5f, 0.25f, por, {}, 0, -1, 0, 0.7f, 4.0f, 0.95f },
        { "Psaltery", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 0, 5.0f, 0, 0, 1.0f, 1, 1, 0, 0, 0, {}, {}, 0, -1, 0.5f, 1 },
        { "Lute", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 10, 5.4f, 0.5f, 0, 1.2f, 1, 1, 0.1f, 0, 0, {}, {}, 0, -1, 0, 1 },
        { "Bray harp", K_PLUCKED, STRINGS, O_PLUCK, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 0, 5.0f, 0, 0, 1.0f, 1, 1, 0, 0, 0, {}, {}, 0, -1, 0.3f, 0.8f },
        { "Chant voices", K_VOICE, WINDS, O_PLAIN, 67, -3.0f, -5.8f, 3.0f, 0, 0, 1.2f, air::VOICE, 0, 0.85f, 5, 5.2f, 0.3f, 0, 1.6f, 1.2f, 1.5f, 0.08f, 5.0f, 1.0f, {}, voiLoud, 43, 3, 0, 1.3f },
        // ---- solo players of the symphony orchestra
        { "Solo violin", K_BOWED, STRINGS, O_PLAIN, 127, -0.3f, -6, 2.2f, -1.8f, 0, 4.7f, air::VIOLIN, 0, 1, 30, 5.7f, 0.45f, 0.5f, 1, 0.95f, 1, 0.12f, 1.5f, 1, sViolin, strLoud, 0, -1, 0, 1, -7 },
        { "Solo viola", K_BOWED, STRINGS, O_PLAIN, 127, 1.2f, -6, 2.2f, -0.4f, 0, 3.8f, air::VIOLA, 0, 1, 28, 5.4f, 0.45f, 0.5f, 1.1f, 1.05f, 1.05f, 0.12f, 1.6f, 1, sViola, strLoud, 0, -1, 0, 1, -6.5f },
        { "Solo cello", K_BOWED, STRINGS, O_PLAIN, 127, 1.4f, -6, 2.2f, -1.6f, 0, 4.2f, air::CELLO, 0, 1, 28, 5.2f, 0.45f, 0.6f, 1.1f, 1.05f, 1.1f, 0.12f, 1.7f, 1, sCello, strLoud, 0, -1, 0, 1, -7.1f },
        { "Solo double bass", K_BOWED, STRINGS, O_PLAIN, 127, 3.1f, -6, 2.2f, -0.6f, 0, 5.1f, air::BASS, 0, 1, 16, 4.8f, 0.4f, 0.5f, 1.3f, 1.2f, 1.1f, 0.1f, 1.4f, 1, sBass, strLoud, 0, -1, 0, 1, -0.1f },
        { "Flute", K_FLUTE, WINDS, O_PLAIN, 127, 2.4f, -6, 3.4f, -3.1f, 0, 4.8f, air::FLUTE, 0, 1, 14, 5, 0.4f, 3.2f, 1.1f, 0.5f, 0.6f, 0.1f, 0.5f, 1, sFlute, xiaLoud, 0, -1, 0, 1, 0.9f },
        { "Oboe", K_REED, WINDS, O_PLAIN, 127, -1.4f, -6, 1, -0.5f, 0, 5.1f, air::OBOE, 0, 1, 16, 5.1f, 0.4f, 1.8f, 1.1f, 0.55f, 0.6f, 0.1f, 0.5f, 0.8f, sOboe, sOboeL, 0, -1, 0, 1, -4.3f },
        { "Clarinet", K_REED, WINDS, O_PLAIN, 127, 3, -6, 1, -5.1f, 0, 6, air::CLARINET, 0, 1, 2, 5, 0.4f, 0.6f, 1.4f, 0.6f, 0.6f, 0.1f, 0.5f, 1, sClarinet, sClarinetL, 0, -1, 0, 1, -1.8f },
        { "Bassoon", K_REED, WINDS, O_PLAIN, 127, 0.6f, -6, 1, -2.5f, 0, 6, air::BASSOON, 0, 1, 9, 4.9f, 0.4f, 1.2f, 1.2f, 0.5f, 0.6f, 0.1f, 0.5f, 1, sBassoon, sBassoonL, 0, -1, 0, 1, -7.9f },
        { "Solo horn", K_REED, WINDS, O_PLAIN, 127, 3.1f, -6, 1, 2.9f, 0, 6, air::HORN, 0, 1, 3, 4.8f, 0.4f, 0.6f, 1.3f, 0.8f, 0.8f, 0.14f, 0.7f, 1, sHorn, sHornL, 0, -1, 0, 1, 5.6f },
        { "Solo trumpet", K_REED, WINDS, O_PLAIN, 127, 0.7f, -6, 1, 0, 0, 5.3f, air::TRUMPET, 0, 1, 11, 5.3f, 0.4f, 0.8f, 1.2f, 0.45f, 0.7f, 0.14f, 1.1f, 1, sTrumpet, sTrumpetL, 0, -1, 0, 1, -0.6f },
        { "Solo trombone", K_REED, WINDS, O_PLAIN, 127, 0.9f, -6, 1, 0.4f, 0, 6, air::TROMBONE, 0, 1, 8, 4.9f, 0.4f, 0.6f, 1.3f, 0.75f, 1.1f, 0.16f, 1, 1, sTrombone, sTromboneL, 0, -1, 0, 1, -2.2f },
        { "Solo tuba", K_REED, WINDS, O_PLAIN, 127, 4.5f, -6, 1, -0.9f, 0, 6, air::TUBA, 0, 1, 3, 4.6f, 0.4f, 0.6f, 1.3f, 0.85f, 0.8f, 0.12f, 2.1f, 1, sTuba, sTubaL, 0, -1, 0, 1, 5.1f },
        // ---- your own; until there is one, a violin
        { "Own 1", K_BOWED, STRINGS, O_PLAIN, 127, 0, -6, 2.2f, 0, 0, 4.5f, air::VIOLIN, 0, 1, 30, 5.7f, 0.45f, 0.5f, 1, 0.95f, 1, 0.12f, 1.5f, 1, sViolin, strLoud },
        { "Own 2", K_BOWED, STRINGS, O_PLAIN, 127, 0, -6, 2.2f, 0, 0, 4.5f, air::VIOLIN, 0, 1, 30, 5.7f, 0.45f, 0.5f, 1, 0.95f, 1, 0.12f, 1.5f, 1, sViolin, strLoud },
        { "Own 3", K_BOWED, STRINGS, O_PLAIN, 127, 0, -6, 2.2f, 0, 0, 4.5f, air::VIOLIN, 0, 1, 30, 5.7f, 0.45f, 0.5f, 1, 0.95f, 1, 0.12f, 1.5f, 1, sViolin, strLoud },
        { "Own 4", K_BOWED, STRINGS, O_PLAIN, 127, 0, -6, 2.2f, 0, 0, 4.5f, air::VIOLIN, 0, 1, 30, 5.7f, 0.45f, 0.5f, 1, 0.95f, 1, 0.12f, 1.5f, 1, sViolin, strLoud },
        { "Own 5", K_BOWED, STRINGS, O_PLAIN, 127, 0, -6, 2.2f, 0, 0, 4.5f, air::VIOLIN, 0, 1, 30, 5.7f, 0.45f, 0.5f, 1, 0.95f, 1, 0.12f, 1.5f, 1, sViolin, strLoud },
        { "Own 6", K_BOWED, STRINGS, O_PLAIN, 127, 0, -6, 2.2f, 0, 0, 4.5f, air::VIOLIN, 0, 1, 30, 5.7f, 0.45f, 0.5f, 1, 0.95f, 1, 0.12f, 1.5f, 1, sViolin, strLoud },
        { "Own 7", K_BOWED, STRINGS, O_PLAIN, 127, 0, -6, 2.2f, 0, 0, 4.5f, air::VIOLIN, 0, 1, 30, 5.7f, 0.45f, 0.5f, 1, 0.95f, 1, 0.12f, 1.5f, 1, sViolin, strLoud },
        { "Own 8", K_BOWED, STRINGS, O_PLAIN, 127, 0, -6, 2.2f, 0, 0, 4.5f, air::VIOLIN, 0, 1, 30, 5.7f, 0.45f, 0.5f, 1, 0.95f, 1, 0.12f, 1.5f, 1, sViolin, strLoud },
        // ---- the parlour. After the curves: bottom, tract, ringing, spread, extra on the fundamental, steady loudness, grit, beating reeds, sounding on, tape
        { "Upright piano", K_PLUCKED, STRINGS, O_PLAIN, 96, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 0, 5.0f, 0, 0, 1.0f, 1, 0.1f, 0, 0, 0, {}, {}, 28, -1, 0.15f, 0.35f },
        { "Felt piano", K_PLUCKED, STRINGS, O_PLAIN, 96, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 0, 5.0f, 0, 0, 1.0f, 1, 0.1f, 0, 0, 0, {}, {}, 28, -1, 0.25f, 0.5f },
        { "Musical saw", K_PURE, STRINGS, O_VOICE, 98, 1.0f, -13.0f, 2.5f, -3.0f, 0, 2.0f, air::VIOLIN, -3, 1.1f, 58, 5.7f, 0.5f, 1.2f, 0.6f, 2.0f, 1.5f, 0.85f, 2.6f, 0.8f, {}, pureLoud, 55, -1, 0, 1, 9.0f, 0, 0, 0, 2600.0f },
        { "Glass harmonica", K_PURE, WINDS, O_PLAIN, 100, 2.0f, -6, 3, 0, 0, 1.5f, air::FLUTE, -14, 1.3f, 0, 5.0f, 0, 0, 1.0f, 2.2f, 0.25f, 0, 0.8f, 0.3f, {}, {}, 55, -1, 0, 0.7f, 0, 0.2f, 0, 0, 2100.0f },
        // early electric
        { "Ondes Martenot", K_PURE, WINDS, O_PLAIN, 100, 1.0f, 0, 1.5f, 0, 0, 1.5f, air::PIPE, -9, 1, 26, 5.0f, 0.6f, 0.3f, 0.9f, 1.2f, 1.4f, 0.4f, 0.8f, 0, spk, pureLoud, 29, -1, 0.8f, 0.5f, 0, 0, 0, 0, 60.0f },
        { "Theremin", K_PURE, WINDS, O_VOICE, 91, 1.0f, -8.0f, 2.0f, -1.0f, 0, 1.5f, air::PIPE, -14, 1, 62, 5.9f, 0.45f, 1.6f, 0.7f, 1.7f, 1.7f, 1.0f, 4.0f, 0, spkOld, pureLoud, 38, -1, 0, 1.5f, 2.0f, 0, 0, 0, 60.0f },
        { "String machine", K_PURE, STRINGS, O_PLAIN, 127, 0.0f, -6.2f, 0.8f, 0, 0, 0, air::FREEREED, 0, 1.3f, 0, 5.0f, 0, 0, 1.0f, 0.8f, 0.04f, 0, 0.3f, 0, stm, pureLoud, 0, -1, 0, 0.35f, 0, 0.5f, 0, 0, 220.0f },
        { "Tape violins", K_BOWED, STRINGS, O_PLAIN, 89, -1.0f, -6, 2, 0, 0, 0, air::VIOLIN, 6, 1.2f, 0, 5.8f, 0, 0, 1.0f, 1.0f, 0.12f, 0, 0.8f, 0.6f, {}, {}, 55, -1, 0, 1.0f, 0, 0.35f, 0, 0, 90.0f, 1.0f },
        { "Tape celli", K_BOWED, STRINGS, O_PLAIN, 65, 1.5f, -6, 2, 0, 0, 0, air::CELLO, 14, 1.2f, 0, 5.0f, 0, 0, 1.0f, 1.0f, 0.12f, 0, 0.8f, 0.6f, {}, {}, 31, -1, 0, 0.8f, 0, 0.35f, 0, 0, 90.0f, 1.0f },
        { "Tape flutes", K_FLUTE, WINDS, O_PLAIN, 89, 1.5f, -6, 2, 0, 0, 0, air::FLUTE, 11, 1.0f, 0, 5.0f, 0, 0, 1.0f, 1.0f, 0.12f, 0, 0.6f, 0.6f, {}, {}, 55, -1, 0, 0.6f, 0, 0.35f, 0, 0, 90.0f, 1.2f },
        { "Tape choir", K_VOICE, WINDS, O_PLAIN, 80, 0.0f, -6, 2, 0, 0, 0, air::VOICE, 11, 1.0f, 0, 5.0f, 0, 0, 1.0f, 1.0f, 0.12f, 0, 1.2f, 0.6f, {}, {}, 48, -1, 0, 1.2f, 0, 0.35f, 0, 0, 120.0f, 1.0f },
        // the carpathians
        { "Village fiddle", K_BOWED, STRINGS, O_CARPATHIAN, 127, 0.5f, -5.5f, 2.2f, 0, 0.09f, 7.0f, air::VIOLIN, 4, 1.05f, 9, 5.8f, 0.6f, 0.3f, 1.8f, 0.7f, 0.9f, 0.50f, 3.4f, 1.6f, vil, bowLoud, 0, -1, 0.4f, 1.5f, 0, 0, 0.05f },
        { "Kontra", K_BOWED, STRINGS, O_PLAIN, 79, 2.0f, -5.7f, 2.0f, 0, 0.09f, 6.5f, air::VIOLA, 5, 1.0f, 3, 5.4f, 0.5f, 0.2f, 2.0f, 0.6f, 0.6f, 0.15f, 3.0f, 1.8f, kon, bowLoud, 0, -1, 0.3f, 1.4f, 0, 0, 0.06f },
        { "Basy", K_BOWED, STRINGS, O_PLAIN, 64, 5.0f, -5.9f, 2.0f, 0, 0.10f, 6.5f, air::CELLO, 6, 0.85f, 3, 5.0f, 0.5f, 0.2f, 2.0f, 0.7f, 0.6f, 0.15f, 3.4f, 1.8f, bsy, bowLoud, 0, -1, 0.3f, 1.2f, 0, 0, 0.07f },
        { "Kaval", K_FLUTE, WINDS, O_CARPATHIAN, 93, 2.0f, -8.6f, 3.6f, 1.0f, 0, 3.0f, air::FLUTE, 7, 0.8f, 24, 5.0f, 0.5f, 3.5f, 1.1f, 0.8f, 1.2f, 0.50f, 3.2f, 1.0f, kvl, irfLoud, 50, -1, 0, 1 },
        { "Fujara", K_FLUTE, WINDS, O_CARPATHIAN, 81, 3.0f, -6, 3, 0, 0, 2.5f, air::PIPE, 9, 0.6f, 10, 4.5f, 0.5f, 3.0f, 1.3f, 1.0f, 0.5f, 0.20f, 2.8f, 0.9f, {}, irfLoud, 41, -1, 0, 1 },
        { "Gajdy", K_REED, WINDS, O_CARPATHIAN, 79, 0.5f, -4.9f, 0.8f, -7.5f, 0, 3.5f, air::REED, -1, 1, 3, 5.6f, 0.5f, 0, 1.5f, 0.3f, 0.25f, 0.10f, 2.2f, 0, gjd, uilLoud, 60, -1, 0, 0.6f, 0, 0.95f, 0.03f },
        { "Cimbalom", K_PLUCKED, STRINGS, O_PLUCK, 93, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 0, 5.0f, 0, 0, 1.0f, 1, 1, 0, 0, 0, {}, {}, 36, -1, 0.5f, 0.8f },
        // the seven strings of the scholars (its vibratos and slides are in the engine: ornament() and updatePlayers())
        { "Guqin", K_PLUCKED, STRINGS, O_PLUCK, 98, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 20, 1.8f, 0.3f, 0, 1.0f, 1, 2.2f, 0, 0, 0, {}, {}, 36, -1, 0.35f, 0.6f },
        { "Nobody", K_ORCH, STRINGS, O_PLAIN, 127, 0, -6, 3, 0, 0, 0, air::VIOLIN, 0, 1, 24, 5.5f, 0, 0, 1, 1, 1, 0, 0, 1, {}, {} },
    } };
    return d;
}
inline const std::array<Def, kInstruments>& defs() { static const std::array<Def, kInstruments>& t = makeDefs(); return t; }   // (asked for many times a block)

// ---------------------------------------------------------------- response tables
using players::kBinsPerOct; using players::kBins; constexpr int kVariants = 6;   // from 20 Hz
struct Response { float resp[kVariants][kBins + 2], loud[kBins + 2]; };

// ---------------------------------------------------------------- your own instruments
// The last eight instruments of the list belong to each instance of the plugin. The engine points this thread at
// its own set before it works, so everything below finds them by number like all the others.
struct Own : Response
{
    bool on = false; Def def; int src = -1, body = -1, hab = -1; float shift = 0.0f;   // which instrument each part comes from (-1: a taught one); size of the body, in octaves
    int like = -1; bool knows = false; players::Model mine;                              // it sounds as one of the measured players does; or it was measured itself while it was taught
    bool starts = false;                                                                // (the beginnings of its notes were heard too)
};
struct Bank { Own own[kOwn]; uint32_t serial = 0; };
inline thread_local const Bank* bank = nullptr;
struct BankScope { const Bank* keep; explicit BankScope (const Bank* b) : keep (bank) { bank = b; } ~BankScope() { bank = keep; } };
inline const Own* ownOf (int id) { return isOwn (id) && bank != nullptr && bank->own[id - OWN1].on ? &bank->own[id - OWN1] : nullptr; }

inline const Def& def (int id) { const Own* o = ownOf (id); return o != nullptr ? o->def : defs()[(size_t) id]; }
inline bool plucked (int id) { return def (id).kind == K_PLUCKED; }
inline int sourceOf (int id) { const Own* o = ownOf (id); return o != nullptr ? o->src : id; }     // whose bow, reed, voice or string
inline int bodyOf (int id)   { const Own* o = ownOf (id); return o != nullptr ? o->body : id; }    // whose body
inline int habitsOf (int id) { const Own* o = ownOf (id); return o != nullptr ? o->hab : id; }     // whose way of playing

// ---------------------------------------------------------------- folk instruments learned from recordings
} // namespace sk::world
#include "FolkData.h"
namespace sk::world
{
inline const players::Model* nearest (int id);
struct Folk
{
    struct One { players::Model model {}; float body[kBins + 2] {}; };
    std::vector<One> all; std::array<const One*, kInstruments> of {};
    Folk()
    {
        using namespace players::data; const int n = (int) (sizeof (folk::kData) / sizeof (folk::kData[0])); all.resize ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            const auto& D = folk::kData[i]; One& o = all[(size_t) i]; std::vector<float> g ((size_t) (D.regs * kDyn * kKnots)); for (size_t k = 0; k < g.size(); ++k) g[k] = 0.1f * (float) D.grid[k];
            players::spread (g.data(), D.regs, D.lo, D.hi, o.model.grid);
            for (int d = 0; d < kDyn; ++d) for (int h = 0; h < 2; ++h) { o.model.start.ms[d][h] = (float) D.ms[d * 2 + h]; for (int p = 0; p < kParts; ++p) for (int t = 0; t < kTimes; ++t) o.model.start.part[d][h][p][t] = 0.01f * (float) D.start[((d * 2 + h) * kParts + p) * kTimes + t]; }
            o.model.life.slow = D.life[0]; o.model.life.fast = D.life[1]; for (int p = 0; p < kParts; ++p) o.model.life.at[p] = D.life[2 + p];
            for (int b = 0; b < kBins + 2; ++b) { const float x = 12.0f * std::log2 (20.0f * std::exp2 ((float) b / kBinsPerOct) / 50.0f); const int j = std::clamp ((int) std::floor (x), 0, kBody - 2); o.body[b] = 0.1f * lerpf ((float) D.body[j], (float) D.body[j + 1], clampf (x - (float) j, 0.0f, 1.0f)); }
            const players::Model* rel = nearest (D.id); const players::Model& near = rel != nullptr ? *rel : players::model (players::FLUTE); o.model.slur = near.slur; o.model.end = near.end; o.model.vib = near.vib;   // (single notes say nothing about slurs)
            of[(size_t) D.id] = &o;
        }
    }
};
inline Folk& folkTable() { static Folk f; return f; }
inline const Folk::One* folkOf (int id) { return id >= 0 && ! isOwn (id) ? folkTable().of[(size_t) id] : nullptr; }

// ---------------------------------------------------------------- measured players
// The twelve soloists are measured at every height and loudness (Players.h); so are the instruments you teach it.
inline const players::Model* measured (int id)
{
    const Own* o = ownOf (id);
    if (o != nullptr) return o->knows ? &o->mine : o->like >= 0 ? &players::model (o->like) : nullptr;
    if (const auto* f = folkOf (id)) return &f->model;
    return id >= SOLO_VIOLIN && id <= SOLO_TUBA ? &players::model (id - SOLO_VIOLIN) : nullptr;
}
// The compass of the others, lowest and highest note, for what changes between the two
struct Compass { uint8_t lo, hi; };
inline Compass compass (int id)
{
    static const std::array<Compass, kInstruments> t = [] {
        std::array<Compass, kInstruments> c; c.fill ({ 48, 84 });
        auto set = [&c] (int i, int lo, int hi) { c[(size_t) i] = { (uint8_t) lo, (uint8_t) hi }; };
        set (GAOHU, 67, 98); set (ERHU, 62, 93); set (ZHONGHU, 55, 84); set (GEHU, 36, 76); set (DIZI, 66, 98); set (XIAO, 62, 86); set (SHENG, 55, 90); set (SUONA, 62, 93); set (GUAN, 52, 79);
        set (MORIN, 41, 79); set (IKH, 28, 62); set (LIMBE, 62, 93); set (EVER, 41, 76); set (THROAT, 36, 62);
        set (HARDANGER, 57, 93); set (NYCKELHARPA, 48, 88); set (TAGELHARPA, 45, 76); set (GAMBA, 38, 79); set (WILLOW, 67, 98); set (GOATHORN, 57, 81); set (LUR, 52, 79);
        set (SARANGI, 48, 79); set (ESRAJ, 48, 79); set (BANSURI, 52, 83); set (SHEHNAI, 60, 86); set (HARMONIUM, 41, 84); set (NEY, 57, 86); set (DUDUK, 54, 76); set (ZURNA, 60, 86);
        set (KEMENCHE, 62, 91); set (KAMANCHEH, 55, 88); set (YAYLI, 40, 76); set (FIDDLE, 55, 93); set (IRFLUTE, 62, 91); set (WHISTLE, 74, 98); set (LOWWHISTLE, 62, 86); set (PIPES, 62, 86);
        set (CONCERTINA, 55, 91); set (ACCORDION, 53, 93); set (HAEGEUM, 56, 88); set (AJAENG, 36, 69); set (DAEGEUM, 58, 93); set (DANSO, 67, 93); set (PIRI, 56, 77); set (TAEPYEONGSO, 62, 86);
        set (VIELLE, 43, 81); set (REBEC, 55, 86); set (HURDY, 55, 86); set (RECORDER, 60, 93); set (SHAWM, 60, 86); set (CRUMHORN, 48, 76); set (BAGPIPE, 62, 81); set (PORTATIVE, 60, 91);
        set (UPRIGHT, 28, 96); set (FELTPIANO, 28, 96); set (SAW, 57, 96); set (GLASSHARM, 55, 98); set (ONDES, 36, 96); set (THEREMIN, 43, 88); set (STRINGMACHINE, 36, 96);
        set (TAPEVIOLINS, 55, 89); set (TAPECELLI, 31, 65); set (TAPEFLUTE, 55, 89); set (TAPECHOIR, 48, 80);
        set (VILLAGEFIDDLE, 55, 91); set (KONTRA, 48, 76); set (BASY, 33, 62); set (KAVAL, 50, 88); set (FUJARA, 43, 79); set (GAJDY, 60, 79); set (CIMBALOM, 36, 93); set (GUQIN, 36, 88);
        for (int i = 0; i < players::kIns; ++i) set (SOLO_VIOLIN + i, players::data::kRange[i][0], players::data::kRange[i][1]);
        return c; }();
    return t[(size_t) std::clamp (id, 0, (int) kInstruments - 1)];
}
inline const players::Model* nearest (int id);
// How far an instrument is asked to play when the orchestra is put together by hand: all of it, not only the seat's part
inline Compass reach (int id)
{
    switch (id)
    {
        case SOPRANO: case TREBLE: return { 60, 84 }; case ALTO: return { 53, 77 }; case TENOR: return { 48, 72 }; case BASS: return { 40, 64 };
        case BALKAN: return { 55, 79 }; case LONGSONG: return { 53, 81 }; case SEANNOS: return { 53, 77 }; case PANSORI: return { 43, 70 }; case CHANT: return { 43, 67 };
        case PIPA: return { 45, 93 }; case GUZHENG: return { 38, 91 }; case RUAN: return { 43, 84 }; case YATGA: return { 43, 91 }; case KANTELE: return { 41, 88 };
        case SITAR: return { 48, 88 }; case SAROD: return { 43, 84 }; case TANPURA: return { 43, 67 }; case OUD: return { 36, 77 }; case QANUN: return { 45, 93 };
        case WIREHARP: return { 43, 93 }; case HARP: return { 28, 100 }; case BOUZOUKI: return { 43, 88 }; case BANJO: return { 48, 88 };
        case GAYAGEUM: return { 36, 86 }; case GEOMUNGO: return { 34, 76 }; case PSALTERY: return { 55, 96 }; case LUTE: return { 36, 81 }; case BRAYHARP: return { 43, 91 };
        default: return isOwn (id) ? Compass { 36, 96 } : compass (id);
    }
}
// Instruments on which one player plays chords
inline bool chordal (int id) { const int k = def (id).kind; return ! isOwn (id) && (k == K_PLUCKED || k == K_FREEREED || id == PORTATIVE || id == GLASSHARM || id == STRINGMACHINE || (id >= TAPEVIOLINS && id <= TAPECHOIR)); }
// Whose beginnings, slurs and restlessness an instrument shares: its own if measured, else its nearest relative's.
// Nobody's for singers and plucked strings.
inline const players::Model* relative (int id)
{
    if (const Own* o = ownOf (id); o != nullptr) { if (o->starts) return &o->mine; if (o->like >= 0) return &players::model (o->like); }
    const Def& d = def (id); id = sourceOf (id);
    if (id < 0) return d.kind == K_BOWED ? &players::model (players::VIOLA) : d.kind == K_FLUTE ? &players::model (players::FLUTE) : d.kind == K_REED ? &players::model (players::OBOE) : nullptr;
    if (id >= SOLO_VIOLIN && id <= SOLO_TUBA) return &players::model (id - SOLO_VIOLIN);
    if (const auto* f = folkOf (id)) return &f->model;
    return nearest (id);
}
// its nearest relative in the orchestra
inline const players::Model* nearest (int id)
{
    const Compass c = compass (id); const int mid = (c.lo + c.hi) / 2;
    switch (defs()[(size_t) id].kind)
    {
        case K_BOWED:    return &players::model (mid >= 72 ? players::VIOLIN : mid >= 62 ? players::VIOLA : mid >= 48 ? players::CELLO : players::DBASS);
        case K_FLUTE:    return &players::model (players::FLUTE);
        case K_FREEREED: return &players::model (players::BASSOON);
        case K_REED:     return &players::model (id == EVER || id == GOATHORN ? players::HORN : id == LUR ? players::TRUMPET : id == DUDUK || id == GUAN || id == PIRI ? players::CLARINET : id == CRUMHORN ? players::BASSOON : players::OBOE);
        default:         return nullptr;
    }
}
// The nearest player of the orchestra, also for an instrument that was measured itself: for how notes end
inline const players::Model* kin (int id)
{
    if (const Own* o = ownOf (id); o != nullptr && o->starts) { const int k = def (id).kind; return k == K_BOWED ? &players::model (o->mine.grid.hi < 70.0f ? players::CELLO : players::VIOLIN) : k == K_FLUTE ? &players::model (players::FLUTE) : k == K_REED ? &players::model (players::OBOE) : k == K_FREEREED ? &players::model (players::BASSOON) : nullptr; }
    if (folkOf (sourceOf (id)) != nullptr) return nearest (sourceOf (id));
    return relative (id);
}
// The flute, oboe, clarinet, bassoon, horn, trumpet, trombone or tuba a blown instrument is, or is nearest to; -1 for the others
inline int windKin (int id)
{
    const int k = def (id).kind; if (k != K_FLUTE && k != K_REED) return -1;
    const players::Model* m = sourceOf (id) >= 0 ? (sourceOf (id) >= SOLO_VIOLIN && sourceOf (id) <= SOLO_TUBA ? &players::model (sourceOf (id) - SOLO_VIOLIN) : nearest (sourceOf (id))) : nullptr;
    return m != nullptr ? (int) (m - &players::model (0)) : k == K_FLUTE ? (int) players::FLUTE : (int) players::OBOE;
}
inline float placeOf (int id, float note) { const Own* o = ownOf (id); if (o != nullptr && o->knows) return clamp01 ((note - o->mine.grid.lo) / std::max (1.0f, o->mine.grid.hi - o->mine.grid.lo)); if (const auto* f = folkOf (sourceOf (id))) return clamp01 ((note - f->model.grid.lo) / std::max (1.0f, f->model.grid.hi - f->model.grid.lo)); const Compass c = compass (sourceOf (id) < 0 ? id : sourceOf (id)); return clamp01 ((note - (float) c.lo) / (float) std::max (1, c.hi - c.lo)); }

// How big a bowed instrument is beside a violin: its bridge and body speak that much lower
inline float bodySize (int id) { const Own* o = ownOf (id); const Compass c = compass (sourceOf (id) < 0 ? id : sourceOf (id)); const float mid = o != nullptr && o->knows ? 0.5f * (o->mine.grid.lo + o->mine.grid.hi) : 0.5f * (float) (c.lo + c.hi); return clampf (std::exp2 ((mid - 77.0f) * 0.05f), 0.35f, 1.2f); }
// The one of the four it is nearest to, and what is left of the difference
inline int bowedKin (int id, float& size)
{
    static const float of[4] = { 1.0f, 0.8f, 0.52f, 0.36f }; const float b = bodySize (id); const int k = b > 0.894f ? 0 : b > 0.645f ? 1 : b > 0.433f ? 2 : 3;
    size = b / of[k]; return k;
}

struct Tables
{
    std::vector<Response> of;
    static float at (const std::vector<Pt>& c, float hz)
    {
        if (c.empty()) return 0.0f;
        if (hz <= c.front().hz) return c.front().db;
        for (size_t i = 1; i < c.size(); ++i)
            if (hz <= c[i].hz)
            {
                const float u = std::log (hz / c[i - 1].hz) / std::log (c[i].hz / c[i - 1].hz);
                return lerpf (c[i - 1].db, c[i].db, smoothstep (u) * 0.5f + u * 0.5f);
            }
        return c.back().db;
    }
    Tables()
    {
        of.resize (kInstruments);
        for (int id = 0; id < kInstruments; ++id) fill (defs()[(size_t) id], id, of[(size_t) id], id >= SOLO_VIOLIN && id <= SOLO_TUBA ? players::tables().body[id - SOLO_VIOLIN] : folkOf (id) != nullptr ? folkOf (id)->body : nullptr);
    }
    // body: a measured response that takes the place of the curve; it holds the real resonances, so there is less to make up
    static void fill (const Def& d, int id, Response& R, const float* body = nullptr)
    {
        const float ripple = body != nullptr ? 0.42f * d.ripple : d.ripple;
        {
            for (int b = 0; b < kBins + 2; ++b) R.loud[b] = d.loud.empty() ? 0.0f : at (d.loud, 20.0f * std::pow (2.0f, (float) b / kBinsPerOct));
            for (int v = 0; v < kVariants; ++v)
            {
                // narrow resonances, about seven to the octave, each player's a little different
                float hz[80], g[80], q[80]; int n = 0;
                for (float f = 90.0f; f < 13000.0f && n < 80; ++n)
                {
                    const uint32_t common = hash32 ((uint32_t) (id * 977 + n * 131)), own = hash32 ((uint32_t) (id * 977 + n * 131 + v * 7717) + 0xA5u);
                    hz[n] = f * (1.0f + 0.05f * (hashUnit (common) - 0.5f) + 0.06f * (hashUnit (own + 1) - 0.5f));
                    g[n] = ripple * (0.9f * (hashUnit (common + 2) * 2.0f - 1.0f) + 0.8f * (hashUnit (own + 3) * 2.0f - 1.0f));
                    q[n] = 9.0f + 16.0f * hashUnit (common + 4);
                    f *= 1.105f;
                }
                for (int b = 0; b < kBins + 2; ++b)
                {
                    const float f = 20.0f * std::pow (2.0f, (float) b / kBinsPerOct);
                    float db = body != nullptr ? body[b] : at (d.curve, f);
                    if (ripple > 0.0f)
                        for (int i = 0; i < n; ++i) { const float x = q[i] * (f / hz[i] - hz[i] / f); if (std::fabs (x) < 12.0f) db += g[i] / (1.0f + x * x); }
                    R.resp[v][b] = db;
                }
            }
        }
    }
};
inline const Tables& tables() { static const Tables t; return t; }
inline const Response& response (int id) { const Own* o = ownOf (id); return o != nullptr ? *o : tables().of[(size_t) id]; }
inline float look (const float* t, float pos)
{
    const float x = clampf (pos, 0.0f, (float) kBins);
    const int i = (int) x;
    return t[i] + (x - (float) i) * (t[i + 1] - t[i]);
}


// ---------------------------------------------------------------- the vocal tract
// Singers are computed the other way round from the instruments above: not from a measured curve, but
// from the resonances of the throat and mouth themselves. Five of them make the vowel, four more
// above stand for the rest of the tube. What makes singing sound like singing is that the first one follows
// the pitch: a trained soprano opens her mouth as she goes up, so that it never falls below the note
// (Joliveau, Garnier, Wolfe); a Bulgarian village singer keeps it on the second harmonic, which gives the
// open, piercing chest voice (Henrich et al. 2007).
constexpr int kTracts = 8, kVowels = 6;   // mm oo oh ah eh ee
struct Tract { float f[kVowels][5]; float bw, upper, h1, twang; };
inline const Tract& tract (int i)
{
    // the four voices of the choir: fitted to twenty professional singers on five vowels (VocalSet, CC BY 4.0). Real resonances are wider than the textbook's
    static const Tract t[kTracts] = {
        { { { 270, 950, 2400, 3500, 4600 }, { 290, 960, 2800, 3750, 4600 }, { 530, 1000, 3000, 3800, 4700 }, { 750, 1240, 3100, 3800, 4750 }, { 540, 1930, 2920, 3850, 4830 }, { 300, 2270, 2950, 4010, 4900 } }, 1.90f, 1080, 1.0f, 2.5f },   // sopranos
        { { { 260, 900, 2300, 3400, 4500 }, { 320, 960, 2650, 3600, 4500 }, { 560, 950, 2950, 3600, 4500 }, { 710, 1170, 2980, 3600, 4500 }, { 540, 1730, 2790, 3550, 4530 }, { 285, 2150, 2850, 3750, 4600 } }, 1.90f, 1050, 2.0f, 3.5f },   // altos
        { { { 250, 880, 2150, 2900, 3600 }, { 390, 880, 2420, 2950, 3500 }, { 490, 950, 2440, 2950, 3450 }, { 650, 1080, 2540, 3000, 3500 }, { 490, 1560, 2300, 3000, 3600 }, { 335, 1880, 2330, 3060, 3600 } }, 1.45f, 980, -1.5f, 4.0f },   // tenors
        { { { 230, 820, 2000, 2700, 3400 }, { 355, 830, 2280, 2720, 3200 }, { 445, 850, 2350, 2720, 3150 }, { 620, 1020, 2420, 2700, 3150 }, { 450, 1530, 2270, 2720, 3200 }, { 265, 1820, 2450, 2950, 3350 } }, 1.25f, 930, -3.0f, 3.5f },   // basses
        { { { 300, 1050, 2600, 3900, 5200 }, { 380, 830, 3000, 4200, 5500 }, { 520, 980, 3130, 4230, 5500 }, { 870, 1320, 3220, 4300, 5550 }, { 590, 2080, 3160, 4250, 5550 }, { 340, 2500, 3340, 4400, 5600 } }, 1.20f, 1200, 4.0f, 0 },   // trebles
        { { { 290, 980, 2450, 3400, 4500 }, { 420, 860, 2850, 3550, 4500 }, { 580, 1020, 2920, 3560, 4500 }, { 850, 1360, 2960, 3580, 4500 }, { 640, 1880, 2940, 3580, 4500 }, { 370, 2300, 3080, 3750, 4600 } }, 0.90f, 1080, -5.0f, 3.5f },   // balkan
        { { { 270, 950, 2350, 3300, 4400 }, { 360, 820, 2450, 3350, 4300 }, { 500, 920, 2550, 3400, 4300 }, { 740, 1240, 2580, 3450, 4300 }, { 520, 1780, 2580, 3450, 4300 }, { 310, 2150, 2750, 3500, 4400 } }, 0.95f, 1050, 1.0f, 1.5f },   // a solo singer, untrained and close
        { { { 240, 850, 2100, 2900, 3700 }, { 380, 760, 2350, 2900, 3600 }, { 520, 900, 2450, 2950, 3600 }, { 740, 1200, 2500, 3000, 3600 }, { 540, 1650, 2480, 3000, 3600 }, { 320, 1900, 2550, 3100, 3700 } }, 0.95f, 980, -4.0f, 3.5f },   // pansori: pressed and hoarse
    };
    return t[i];
}
// power response of the tract at every harmonic, as 10 log10 (db: aligned, room for kMaxPartials)
inline void tractResponse (int ti, float vowel, float f0, float scale, uint32_t who, int K, float* db, float& level, float& noiseHz)
{
    const Tract& T = tract (ti);
    vowel = clampf (vowel, 0.0f, (float) kVowels - 1.0f);
    const int v0 = std::min ((int) vowel, kVowels - 2); const float x = vowel - (float) v0;
    static const float vowelDb[kVowels] = { -11.0f, -4.5f, -2.0f, 0.0f, -1.0f, -4.0f };
    level = lerpf (vowelDb[v0], vowelDb[v0 + 1], x);
    const float hum = clamp01 (1.0f - vowel);
    float F[9], Q[9];
    for (int i = 0; i < 5; ++i)
        F[i] = lerpf (T.f[v0][i], T.f[v0 + 1][i], x) * scale * (1.0f + (ti < 4 ? (i == 0 ? 0.085f : i == 1 ? 0.075f : 0.06f) : i < 2 ? 0.045f : 0.03f) * (hashUnit (who + (uint32_t) i * 37u) * 2.0f - 1.0f));   // no two throats are alike
    const float open = clamp01 (vowel * 0.5f);   // a closed mouth can't follow
    if (ti == 5) F[0] = lerpf (F[0], clampf (2.0f * f0, 480.0f, 1050.0f), 0.82f * open);
    else
    {
        const bool man = ti == 2 || ti == 3 || ti == 7;
        const float follow = clampf (f0 * (man ? 1.0f : 1.04f), 0.0f, man ? 700.0f : 1080.0f);
        const float d = (follow - F[0]) / 60.0f;   // a soft maximum
        F[0] += 60.0f * (d > 8.0f ? d : std::log1p (fastExp (d))) * open;
    }
    F[1] = std::max (F[1], F[0] + 170.0f * scale);
    F[2] = std::max (F[2], F[1] + 350.0f * scale);
    const float bw[5] = { (55.0f + 40.0f * F[0] / 1000.0f * F[0] / 1000.0f) * T.bw, (85.0f + 160.0f * hum) * T.bw, (125.0f + 200.0f * hum) * T.bw, (170.0f + 200.0f * hum) * T.bw, 230.0f * T.bw };
    for (int i = 0; i < 5; ++i) Q[i] = F[i] / bw[i];
    for (int i = 5; i < 9; ++i) { F[i] = F[4] + T.upper * scale * (float) (i - 4); Q[i] = F[i] / ((260.0f + 90.0f * (float) (i - 4)) * T.bw); }
    float a2[9], b[9];
    for (int i = 0; i < 9; ++i) { a2[i] = (f0 / F[i]) * (f0 / F[i]); b[i] = 1.0f / (Q[i] * Q[i]) - 2.0f; }
    // (1 - r)^2 + r / Q^2 for each resonance, multiplied up; r is the square of the harmonic's place against it
#if SK_SIMD_SSE
    {
        const __m128 one = _mm_set1_ps (1.0f), f = _mm_set1_ps (f0), humDb = _mm_set1_ps (-13.0f * hum / 700.0f), tw = _mm_set1_ps (T.twang), tc = _mm_set1_ps (3000.0f * scale), zero = _mm_setzero_ps();
        __m128 n = _mm_setr_ps (1, 2, 3, 4);
        for (int k = 0; k < K; k += 4, n = _mm_add_ps (n, _mm_set1_ps (4.0f)))
        {
            const __m128 n2 = _mm_mul_ps (n, n), hz = _mm_mul_ps (f, n); __m128 p = one;
            for (int i = 0; i < 9; ++i) { const __m128 r = _mm_mul_ps (n2, _mm_set1_ps (a2[i])); p = _mm_mul_ps (p, _mm_add_ps (one, _mm_mul_ps (r, _mm_add_ps (_mm_set1_ps (b[i]), r)))); }
            __m128 y = _mm_mul_ps (_mm_set1_ps (-3.0103f), log2x4 (_mm_max_ps (p, _mm_set1_ps (1.0e-12f))));
            if (hum > 0.0f) y = _mm_add_ps (y, _mm_mul_ps (humDb, _mm_min_ps (_mm_set1_ps (700.0f), _mm_max_ps (zero, _mm_sub_ps (hz, _mm_set1_ps (330.0f))))));   // lips closed: only the nose speaks
            if (T.twang > 0.0f) { const __m128 z = _mm_mul_ps (_mm_sub_ps (hz, tc), _mm_set1_ps (1.0f / 520.0f)); y = _mm_add_ps (y, _mm_mul_ps (tw, exp2x4 (_mm_mul_ps (_mm_set1_ps (-1.442695041f), _mm_mul_ps (z, z))))); }
            y = _mm_sub_ps (y, _mm_mul_ps (_mm_set1_ps (0.0022f), _mm_max_ps (zero, _mm_sub_ps (hz, _mm_set1_ps (7000.0f)))));
            _mm_store_ps (db + k, y);
        }
    }
#else
    for (int k = 0; k < K; ++k)
    {
        const float n2 = (float) ((k + 1) * (k + 1)), hz = f0 * (float) (k + 1); float p = 1.0f;
        for (int i = 0; i < 9; ++i) { const float r = n2 * a2[i]; p *= 1.0f + r * (b[i] + r); }
        db[k] = -3.0103f * fastLog2 (std::max (p, 1.0e-12f));
        if (hum > 0.0f) db[k] -= hum * 13.0f * clamp01 ((hz - 330.0f) / 700.0f);            // lips closed: only the nose speaks
        if (T.twang > 0.0f) { const float z = (hz - 3000.0f * scale) / 520.0f; db[k] += T.twang * fastExp (-z * z); }
        if (hz > 7000.0f) db[k] -= (hz - 7000.0f) * 0.0022f;
    }
#endif
    db[0] += T.h1;
    noiseHz = clampf (F[1] * 1.25f, 700.0f, 3200.0f);
}

// ---------------------------------------------------------------- instruments that bring their own drone
// Uilleann pipes, bagpipe and hurdy-gurdy: the player who holds the drone sounds all of its pipes or strings at once.
// They stand in whole-number ratios, so together they are one harmonic series on the lowest of them.
enum Role { R_MELODY, R_DRONE, R_CHORD };
struct DronePipe { int mult; float db, tilt, even; };
struct Drones { int n; DronePipe pipe[3]; int lo; };   // lo: the lowest note the drone can stand on; it spans an octave from there
inline const Drones* drones (int id)
{
    static const Drones uilleann { 3, { { 1, -10, -8.5f, -7 }, { 2, -11, -8.5f, -7 }, { 4, 0, -8.5f, -6 } }, 36 };   // bass, baritone, tenor: three octaves
    static const Drones hurdy { 3, { { 1, -6, -5.5f, 0 }, { 2, -5, -5.5f, 0 }, { 3, -1, -5.0f, 0 } }, 36 };          // two bourdons and, a fifth higher, the trompette
    static const Drones bagpipe { 2, { { 1, 0, -6.0f, -4 }, { 2, -5, -6.0f, -4 } }, 43 };
    static const Drones gajdy { 3, { { 1, 0, -5.4f, -7 }, { 3, -7, -5.8f, -7 }, { 4, -5, -5.8f, -7 } }, 36 };        // one long drone on the shoulder and two in the chanter, a fifth and an octave above its own octave
    id = sourceOf (id);
    return id == PIPES ? &uilleann : id == HURDY ? &hurdy : id == BAGPIPE ? &bagpipe : id == GAJDY ? &gajdy : nullptr;
}
inline int droneNote (int id, int midi) { const int lo = drones (id)->lo; return lo + (((midi - lo) % 12) + 12) % 12; }

// What a player's spectrum depends on besides SpecIn
struct Player
{
    int variant = 0;        // which instrument of its kind
    float shift = 0.0f;     // its size, in table bins
    float jitter = 0.0f;    // momentary change of colour, dB per octave
    float focusHz = 0.0f, focus = 0.0f;   // throat singing: the lifted overtone and how far it is lifted, 0..1
    float vowel = 3.0f;     // singers: 0 mm, 1 oo, 2 oh, 3 ah, 4 eh, 5 ee
    uint32_t who = 0;       // this singer
    int role = R_MELODY;    // with a drone instrument: melody, drone, or the chords of the regulators
    float buzz = 0.0f;      // hurdy-gurdy: how hard the loose bridge rattles, 0..1
    float beat = 0.0f;      // slow phase between two reeds or drone pipes, in cycles of the fundamental
    int ins = -1, ins2 = -1; float insX = 0.0f;   // symphony winds and brass: which instrument this player holds (players::Ins), and one it is turning into
    float mix = 0.0f;       // the two people measured on each instrument of the orchestra: how much of the second is in this one
    float ens[3] {}; bool ensemble = false;       // string machine: how far behind each of the three delays is, in cycles of the fundamental
    uint32_t notes = 0, stroke = 0;   // what makes each note of this player its own, and each time it is played
};

// Two neighbouring notes of one instrument are not the same sound moved by a semitone: another string, another length of tube,
// other resonances under every harmonic. Measured on the recorded players: what is left when height, loudness and the body are
// taken out. A glide passes from one to the next. most: dB either way
inline void eachNote (const Player& pl, float f0, float most, int K, float* db)
{
    if (most <= 0.0f || pl.notes == 0) return;
    const float note = 69.0f + 12.0f * std::log2 (std::max (f0, 8.0f) / 440.0f); const int n = (int) std::floor (note); const float x = smoothstep (note - (float) n);
    const uint32_t a = hash32 (pl.notes + (uint32_t) n * 2654435761u), b = hash32 (pl.notes + (uint32_t) (n + 1) * 2654435761u), again = pl.stroke | 1u;
    for (int k = 0; k < K; ++k)
    {
        const uint32_t h = (uint32_t) k * 97u, p = hash32 (a + h), q = hash32 (b + h); constexpr float u = 1.0f / 16777216.0f;
        const float own = u * lerpf ((float) (p >> 8), (float) (q >> 8), x), now = u * lerpf ((float) ((p * again) >> 8), (float) ((q * again) >> 8), x);
        db[k] += (k == 0 ? 0.75f : 1.0f) * most * (1.7f * own + 0.6f * now - 1.15f);
    }
}

// The size of the body follows the register within a family: a low erhu note is played on a zhonghu.
inline float bodyShift (int id, float f0)
{
    const Own* own = ownOf (id); float oct = own != nullptr ? -own->shift : 0.0f; id = bodyOf (id);
    if (id == GAOHU) oct = 0.27f;
    else if (id == ZHONGHU) oct = -0.38f;
    if (id == GAOHU || id == ERHU) oct += clampf (std::log2 (f0 / 293.7f), -1.0f, 0.0f) * 0.38f;
    if (id == GEHU || id == IKH) oct += clampf (std::log2 (f0 / 65.4f), -1.0f, 0.0f) * 0.4f;
    if (id == MORIN) oct += clampf (std::log2 (f0 / 174.6f), -1.0f, 0.0f) * 0.35f + clampf (std::log2 (f0 / 700.0f), 0.0f, 1.0f) * 0.25f;
    if (id == GAMBA || id == YAYLI || id == ESRAJ || id == TAGELHARPA) oct += clampf (std::log2 (f0 / 130.8f), -1.6f, 0.0f) * 0.42f + clampf (std::log2 (f0 / 400.0f), 0.0f, 1.5f) * 0.35f;
    if (id == HARDANGER || id == NYCKELHARPA || id == SARANGI || id == KEMENCHE || id == KAMANCHEH) oct += clampf (std::log2 (f0 / 246.9f), -1.5f, 0.0f) * 0.4f;
    if (id == BANSURI || id == NEY || id == DUDUK) oct += clampf (std::log2 (f0 / 440.0f), -1.0f, 1.0f) * 0.2f;
    if (id == FIDDLE || id == HAEGEUM || id == REBEC) oct += clampf (std::log2 (f0 / 246.9f), -1.5f, 0.0f) * 0.4f;
    if (id == VIELLE || id == AJAENG) oct += clampf (std::log2 (f0 / 196.0f), -2.2f, 0.0f) * 0.42f + clampf (std::log2 (f0 / 500.0f), 0.0f, 1.5f) * 0.3f;
    if (id == SHAWM || id == CRUMHORN || id == RECORDER) oct += clampf (std::log2 (f0 / 440.0f), -1.6f, 1.0f) * 0.35f;
    if (id == DAEGEUM || id == IRFLUTE) oct += clampf (std::log2 (f0 / 587.3f), 0.0f, 1.0f) * 0.15f;
    if (id == VILLAGEFIDDLE) oct += clampf (std::log2 (f0 / 246.9f), -1.5f, 0.0f) * 0.4f;
    if (id == KONTRA || id == BASY) oct += clampf (std::log2 (f0 / (id == KONTRA ? 196.0f : 98.0f)), -1.5f, 0.0f) * 0.35f;
    if (id == KAVAL) oct += clampf (std::log2 (f0 / 440.0f), -1.0f, 1.0f) * 0.15f;
    if (id == DIZI) oct += clampf (std::log2 (f0 / 1200.0f), 0.0f, 1.0f) * 0.12f;
    return oct * kBinsPerOct;
}

// All the drone pipes (or strings) of one player at once.
inline void droneSpectrum (int id, const SpecIn& in, const Player& pl, float bodyAmt, SpecOut& o)
{
    const auto& L = logTable();
    const Def& d = def (id);
    const Drones& D = *drones (id);
    static const std::vector<Pt> pipe = { { 60, -6 }, { 120, -2 }, { 250, 0 }, { 500, 2 }, { 900, 2 }, { 1400, 0 }, { 2100, 1 }, { 2800, -4 }, { 4000, -11 }, { 6000, -24 } };   // a drone's bell
    const float nyq = 0.45f * in.sr, respScale = 0.6f + 0.8f * bodyAmt;
    const int K = std::max (1, std::min ((int) std::floor (nyq / std::max (in.f0, 1.0f)), kMaxPartials));
    const float base = std::log2 (std::max (in.f0, 1.0f) / 20.0f) * kBinsPerOct - pl.shift;
    const float* resp = response (id).resp[pl.variant % kVariants]; id = sourceOf (id);
    float p[kMaxPartials] {};
    for (int j = 0; j < D.n; ++j)
    {
        const auto& q = D.pipe[j];
        // the pipes are never tuned perfectly: their levels wander against each other
        const float wander = 1.3f * fastSinCycles ((float) std::fmod (pl.beat * (0.6f + 0.35f * (float) j) * 0.0011f + 0.3f * (float) j, 1.0f));
        const bool dog = id == HURDY && j == 2;
        const float tilt = q.tilt + 1.6f * in.colour - 1.2f * (1.0f - in.dyn) + (dog ? 2.6f * pl.buzz : 0.0f);
        for (int n = 1; n * q.mult <= K; ++n)
        {
            const int k = n * q.mult;
            const float hz = in.f0 * (float) k;
            float db = q.db + wander + tilt * L.log2k[n];
            if ((n & 1) == 0 && n <= 12) db += q.even * (1.0f - (float) n / 14.0f);
            db += id == HURDY ? look (resp, base + L.log2k[k] * kBinsPerOct) * respScale : Tables::at (pipe, hz) * respScale;
            if (dog && pl.buzz > 0.0f) db += pl.buzz * (20.0f * smoothstep ((hz - 450.0f) / 1500.0f) - 4.0f * smoothstep ((hz - 4200.0f) / 2500.0f));
            p[k - 1] += fastExp2 (db * 0.3321928f);
        }
    }
    float sum = 0.0f;
    for (int k = 0; k < K; ++k) { const float edge = (nyq - in.f0 * (float) (k + 1)) / (0.06f * in.sr); if (edge < 1.0f) p[k] *= clamp01 (edge); sum += p[k]; }
    const float norm = 1.0f / std::max (sum, 1.0e-12f);
    for (int k = 0; k < K; ++k) o.a[k] = std::sqrt (p[k] * norm);
    for (int k = K; k < kMaxPartials; ++k) o.a[k] = 0.0f;
    o.K = K; o.levelDb = d.levelDb - (id == HURDY ? 5.0f : 3.0f) + (id == HURDY ? 8.0f * pl.buzz : 0.0f); o.toneDb = o.airMin = o.airRing = o.airOpen = 0.0f; o.noise = 0.6f + (id == HURDY ? 1.2f * pl.buzz : 0.0f); o.vibScale = 0.0f; o.airTop = 0.0f;
}

// The drawer of the ondes Martenot, from one end of the control to the other: onde (a sine), petit gambe (a triangle), then gambe (a square) with the
// even harmonics of creux and the octave stop, both at full (nearly a sawtooth), and nasillard (a narrow pulse, hardly any fundamental).
// Every player has the switches a little differently.
inline void drawer (float pos, uint32_t who, int K, float* db)
{
    const float x = clampf (pos + 0.16f * (hashUnit (who + 77u) - 0.5f), 0.0f, 1.0f) * 4.0f; const int i = std::min (3, (int) x); const float u = smoothstep (x - (float) i);
    static const float reg[5][5] = { { 1, 0.10f, 0, 0, 0 }, { 0.45f, 1, 0.10f, 0.12f, 0 }, { 0.2f, 0.45f, 0.60f, 0.38f, 0 }, { 0, 0, 1, 0.95f, 0.15f }, { 0, 0, 0.12f, 0.10f, 1 } };   // onde, petit gambe, gambe, creux, nasillard
    float m[5]; for (int j = 0; j < 5; ++j) m[j] = lerpf (reg[i][j], reg[i + 1][j], u);
    for (int k = 1; k <= K; ++k)
    {
        const float n = (float) k, odd = (k & 1) ? 1.0f : 0.0f;
        const float a = (k == 1 ? m[0] : 0.0f) + odd * (m[1] / (n * n) + m[2] / n) + (1.0f - odd) * m[3] / n + m[4] * 2.6f * std::fabs (std::sin (0.19f * n)) / n * (n / (n + 2.5f));
        db[k - 1] = 6.0206f * std::log2 (std::max (a, 1.0e-5f));
    }
}

// Spectrum of one player, normalised to unit power. bodyAmt scales the response (0.5: as measured).
inline void spectrum (int id, const SpecIn& in, const Player& pl, float bodyAmt, SpecOut& o)
{
    if (pl.role == R_DRONE && drones (id) != nullptr) { droneSpectrum (id, in, pl, bodyAmt, o); return; }
    const auto& L = logTable();
    const Def& d = def (id);
    const float nyq = 0.45f * in.sr;
    int K = (int) std::floor (nyq / std::max (in.f0, 1.0f));
    K = std::max (1, std::min (K, std::min (in.kCap >= 40 ? kMaxPartials : in.kCap, kMaxPartials)));
    const float A = in.techAmt;
    o.plain(); o.K = K; o.levelDb = d.levelDb;

    // measured players: the harmonics as they are at this height and loudness. The others: a slope, and what height
    // does to a relative of theirs beyond what the body explains
    const players::Model* M = measured (id); const float* height0 = nullptr; const float* height1 = nullptr; float hx = 0.0f;
    alignas (32) float srcDb[kMaxPartials];
    float tilt = 2.4f * in.colour + 3.0f * in.bite + pl.jitter, even = 0.0f;   // dB per octave
    const int src = sourceOf (id); const bool drawn = src == ONDES;
    if (drawn) { drawer (in.pos, pl.who, K, srcDb); tilt -= d.soft * (1.0f - in.dyn); }
    else if (M != nullptr) { players::source (M->grid, in.f0, in.dyn + 0.25f * in.bite, K, srcDb); if (folkOf (id) == nullptr) tilt += d.tilt + 6.0f; }   // (the rest of the slope is Bright, in the workshop)
    else
    {
        tilt += d.tilt - d.soft * (1.0f - in.dyn); even = d.even;
        if (sourceOf (id) == SOLO_CLARINET) even = lerpf (-26.0f, 1.0f, smoothstep ((std::log2 (in.f0 / 466.0f) - 0.05f) / 0.2f));   // odd harmonics only, until the register key opens
        const int cls = d.kind == K_BOWED ? 0 : d.kind == K_FLUTE ? 1 : d.kind == K_REED ? 2 : -1;
        if (cls >= 0)
        {
            const float h = placeOf (id, 69.0f + 12.0f * std::log2 (std::max (in.f0, 8.0f) / 440.0f)) * (float) (players::kPlaces - 1); const int h0 = std::min (players::kPlaces - 2, (int) h);
            hx = h - (float) h0; height0 = players::tables().height[cls][h0]; height1 = players::tables().height[cls][h0 + 1];
        }
    }
    const float beta = d.beta, combDepth = 0.55f;
    if (d.kind != K_BOWED)
    {
        if (d.tract < 0 && ! drawn) tilt += (in.pos - 0.5f) * 5.0f;   // (singers change their vowel instead)
        switch (in.tech)
        {
            case tech::W_FLUTTER: o.noise *= 1.0f + 0.35f * A; break;
            case tech::W_BREATHY: tilt -= 4.0f * A; o.noise *= 1.0f + 3.0f * A; o.airTop = 0.25f * A; o.levelDb -= 4.0f * A; o.vibScale = 1.0f - 0.4f * A; break;
            case tech::W_GROWL:   tilt += 1.5f * A; o.noise *= 1.0f + 0.3f * A; break;
            case tech::W_AIR:     o.onlyAir (A, d.kind == K_VOICE ? 40.0f : d.kind == K_FLUTE ? 20.0f : 24.0f, d.kind == K_VOICE ? 12.0f : d.kind == K_FLUTE ? 13.0f : 20.0f, d.kind == K_VOICE ? 0.0f : d.kind == K_FLUTE ? 0.55f : 0.24f); if (d.kind != K_VOICE) o.airTop = (d.kind == K_FLUTE ? -1.1f : -0.6f) * A; break;
            case tech::W_WHISTLE: o.noise *= 1.0f + 1.6f * A; o.airMin = 0.25f * A; o.levelDb -= 5.0f * A; o.vibScale = 1.0f - 0.8f * A; break;
            default: break;
        }
    }
    const float respScale = 0.6f + 0.8f * bodyAmt;
    const float base = std::log2 (std::max (in.f0, 1.0f) / 20.0f) * kBinsPerOct - pl.shift - bodyShift (id, in.f0);
    const Response& T = response (id); const float* resp = T.resp[pl.variant % kVariants]; const float* loud = T.loud;
    const float loudAmt = in.dyn - 0.5f + 0.5f * in.bite;
    alignas (32) float sung[kMaxPartials];
    const bool sings = d.tract >= 0;
    if (sings)
    {
        float lv = 0.0f, nz = 2200.0f;
        const Own* own = ownOf (id);
        tractResponse (d.tract, pl.vowel, in.f0, std::exp2 (pl.shift / (float) kBinsPerOct - (own != nullptr ? own->shift : 0.0f)), pl.who, K, sung, lv, nz);
        o.levelDb += lv; o.airTop = 0.6f * std::log2 (nz / 2200.0f);
    }
    const int who = src >= SOLO_VIOLIN && src <= SOLO_TUBA && src == bodyOf (id) ? src - SOLO_VIOLIN : -1;
    alignas (32) float second[kMaxPartials]; const bool two = who >= 0 && M != nullptr && pl.mix > 0.0f;
    if (two) { players::source (players::tables().gridB[who], in.f0, in.dyn + 0.25f * in.bite, K, second); for (int k = 0; k < K; ++k) second[k] += look (players::tables().bodyB[who], base + L.log2k[k + 1] * kBinsPerOct) * respScale; }
    const float cb = 2.0f * std::cos (kPi * beta);
    float sm2 = 0.0f, sm1 = std::sin (kPi * beta);
    const float focusW = clamp01 (pl.focus);
    const float kaba = src == KAVAL ? smoothstep ((311.0f - in.f0) / 120.0f) : 0.0f;   // the lowest notes of a kaval speak with their octave
    alignas (32) float dbs[kMaxPartials + 4];
    for (int k = 1; k <= K; ++k)
    {
        const float pos = base + L.log2k[k] * kBinsPerOct;
        float db = (sings ? sung[k - 1] : look (resp, pos)) * respScale;
        if (kaba > 0.0f && k <= 4) { static const float up[4] = { -5.0f, 8.0f, 3.0f, 2.0f }; db += kaba * up[k - 1]; }
        if (M != nullptr || drawn) { db += srcDb[k - 1]; if (two) db = lerpf (db, second[k - 1], pl.mix); }
        else
        {
            db += look (loud, pos) * loudAmt;
            if ((k & 1) == 0 && k <= 12) db += even * (1.0f - k / 14.0f);
            if (k == 1) db += d.h1;
            if (height0 != nullptr) db += 0.8f * lerpf (height0[k - 1], height1[k - 1], hx);
        }
        if (focusW > 0.0f)
        {   // the merged formants: one harmonic stands out, everything above and beside it is held back
            const float x = (k * in.f0 - pl.focusHz) / in.f0;
            db += focusW * (37.0f * fastExp (-x * x * 2.3f) - (k * in.f0 > 700.0f ? 9.0f : 5.0f));
        }
        dbs[k - 1] = db + tilt * L.log2k[k];
    }
    {
        static const float mostOf[players::kIns] = { 6.8f, 6.6f, 6.4f, 5.8f, 7.0f, 6.0f, 7.0f, 7.2f, 2.8f, 2.9f, 4.2f, 3.4f };
        eachNote (pl, in.f0, (who >= 0 ? mostOf[who] : src == PORTATIVE ? 6.5f : d.kind == K_BOWED || d.kind == K_FLUTE || d.kind == K_REED ? 3.2f : d.kind == K_FREEREED ? (src == ACCORDION ? 6.5f : 3.0f) : 0.0f) * respScale * (1.0f - focusW), K, dbs);
    }
    if (d.kind == K_BOWED) { SpecIn q = in; if (sings) q.pos = 0.5f; float size = 1.0f; const int k = bowedKin (id, size); technique::bowed (q, k, size, K, dbs, o); }   // (a string in a throat: the mouth moves instead)
    else if (in.tech == tech::W_FLUTTER || in.finger > 0.0f) { const int w = windKin (id); if (w >= players::FLUTE && w <= players::BASSOON) technique::blown (in, w, K, dbs, o); }
    dbToGains (dbs, o.a, K);
    float sumsq = 0.0f;
    const bool plain = ! (beta > 0.0f || d.beat > 0.0f || pl.ensemble);
    if (plain)
        for (int k = 0; k < K; ++k) { const float edge = (nyq - (float) (k + 1) * in.f0) / (0.06f * in.sr); if (edge < 1.0f) o.a[k] *= clamp01 (edge); sumsq += o.a[k] * o.a[k]; }
    else
    for (int k = 1; k <= K; ++k)
    {
        float a = o.a[k - 1];
        if (beta > 0.0f)
        {
            const float sv = k == 1 ? sm1 : cb * sm1 - sm2;
            if (k > 1) { sm2 = sm1; sm1 = sv; }
            a *= (1.0f - combDepth) + combDepth * std::sqrt (std::fabs (sv));
        }
        const float edge = (nyq - k * in.f0) / (0.06f * in.sr);
        if (edge < 1.0f) a *= clamp01 (edge);
        if (d.beat > 0.0f)
        {   // two reeds a little apart: every harmonic beats at its own speed
            const float ph = (float) k * pl.beat * d.beat * 5.7779e-4f; sumsq += a * a;   // (cents to a ratio)
            o.a[k - 1] = a * (0.60f + 0.42f * fastSinCycles (ph - std::floor (ph))) * 1.36f; continue;
        }
        if (pl.ensemble)
        {   // the sum of the three delays: every harmonic goes its own way through them
            auto c = [&] (float x) { x = (float) k * x + 0.25f; return fastSinCycles (x - std::floor (x)); };
            sumsq += a * a; o.a[k - 1] = a * std::sqrt (std::max (0.0f, 1.0f + 0.6666667f * (c (pl.ens[0] - pl.ens[1]) + c (pl.ens[1] - pl.ens[2]) + c (pl.ens[0] - pl.ens[2])))); continue;
        }
        o.a[k - 1] = a; sumsq += a * a;
    }
    const float norm = 1.0f / std::sqrt (std::max (sumsq, 1.0e-12f));
    for (int k = 0; k < K; ++k) o.a[k] *= norm;
    for (int k = K; k < kMaxPartials; ++k) o.a[k] = 0.0f;
}

// ---------------------------------------------------------------- the symphony
// Each player holds a real instrument: a violin, a viola, a cello or a double bass in the strings, a flute, an oboe, a
// clarinet or a bassoon in the woodwinds, horns, trumpets, trombones with a tuba below them.
inline void orchestraSpectrum (int sec, const SpecIn& in, const Player& pl, float bodyAmt, SpecOut& o)
{
    const auto& L = logTable();
    const float nyq = 0.45f * in.sr;
    int K = (int) std::floor (nyq / std::max (in.f0, 1.0f));
    K = std::max (1, std::min (K, std::min (in.kCap >= 40 ? kMaxPartials : in.kCap, kMaxPartials)));
    const float A = in.techAmt, c = in.colour;
    o.plain(); o.K = K;
    float d = in.dyn, tilt = 0.0f, slope = 0.0f, fc = 1000.0f;   // dB per octave, and per octave above the bell's cutoff
    if (in.family == STRINGS) { tilt = 2.4f * c + 3.0f * in.bite + pl.jitter; d += 0.25f * in.bite; }
    else if (in.family == BRASS)
    {
        static const float cut[3] = { 640.0f, 1350.0f, 760.0f }; const int kind = sec == TP ? 1 : sec == LB ? 2 : 0; fc = cut[kind];
        if (kind == 2) fc *= clampf (std::sqrt (in.f0 / 147.0f), 0.55f, 1.15f);
        slope = 2.5f * c + 4.0f * in.bite + 3.0f * (in.pos - 0.5f); d += 0.25f * in.bite;
        switch (in.tech)
        {
            case tech::B_GROWL:   slope += 1.2f * A; break;
            case tech::B_CUIVRE:  d = lerpf (d, std::max (d, 0.92f), A); o.levelDb += 2.0f * A; break;   // forced: brassy at any dynamic (the blare itself: technique::blown)
            case tech::B_FLUTTER: o.noise *= 1.0f + 0.4f * A; break;
            case tech::B_AIR:     o.onlyAir (A, 27.0f, 12.0f, 0.3f); break;
            default: break;
        }
    }
    else
    {
        tilt = 2.4f * c + 3.0f * in.bite + (in.pos - 0.5f) * 5.0f + pl.jitter; o.noise = 1.0f + std::max (0.0f, in.pos - 0.5f) * 1.5f; d += 0.2f * in.bite;
        switch (in.tech)
        {
            case tech::W_FLUTTER: o.noise *= 1.0f + 0.35f * A; break;
            case tech::W_BREATHY: tilt -= 4.0f * A; o.noise *= 1.0f + 3.0f * A; o.levelDb -= 4.0f * A; o.vibScale = 1.0f - 0.4f * A; o.airTop = 0.25f * A; break;
            case tech::W_GROWL:   tilt += 1.5f * A; o.noise *= 1.0f + 0.3f * A; break;
            case tech::W_AIR:     if (pl.ins == players::FLUTE) o.onlyAir (A, 20.0f, 13.0f, 0.55f); else o.onlyAir (A, 24.0f, 20.0f, 0.24f); o.airTop = (pl.ins == players::FLUTE ? -1.1f : -0.6f) * A; break;
            case tech::W_WHISTLE: o.noise *= 1.0f + 1.6f * A; o.airMin = 0.25f * A; o.levelDb -= 5.0f * A; o.vibScale = 1.0f - 0.8f * A; break;
            default: break;
        }
    }
    const float respScale = 0.6f + 0.8f * bodyAmt, base = std::log2 (std::max (in.f0, 1.0f) / 20.0f) * kBinsPerOct;
    alignas (32) float db[kMaxPartials], other[kMaxPartials];
    const float far = sec == SO ? 0.0f : 1.0f;   // (the soloist stands in front of the others)
    alignas (32) float second[kMaxPartials];
    auto one = [&] (int ins, float* out)
    {
        players::source (players::model (ins).grid, in.f0, d, K, out);
        const float *resp = response (SOLO_VIOLIN + ins).resp[pl.variant % kVariants], *hall = players::tables().section[ins], *bodyB = players::tables().bodyB[ins];
        for (int k = 0; k < K; ++k) out[k] += look (resp, base + L.log2k[k + 1] * kBinsPerOct - pl.shift) * respScale;
        if (pl.mix > 0.0f) { players::source (players::tables().gridB[ins], in.f0, d, K, second); for (int k = 0; k < K; ++k) out[k] = lerpf (out[k], second[k] + look (bodyB, base + L.log2k[k + 1] * kBinsPerOct - pl.shift) * respScale, pl.mix); }
        if (far > 0.0f) for (int k = 0; k < K; ++k) out[k] += look (hall, base + L.log2k[k + 1] * kBinsPerOct);
        static const float most[players::kIns] = { 6.8f, 6.6f, 6.4f, 5.8f, 7.0f, 6.0f, 7.0f, 7.2f, 2.8f, 2.9f, 4.2f, 3.4f }; eachNote (pl, in.f0, most[ins] * respScale, K, out);
    };
    one (pl.ins, db);
    if (pl.ins2 >= 0 && pl.insX > 0.0f) { one (pl.ins2, other); for (int k = 0; k < K; ++k) db[k] = lerpf (db[k], other[k], pl.insX); }
    float sumsq = 0.0f;
    for (int k = 0; k < K; ++k)
    {
        const float hz = in.f0 * (float) (k + 1), x = hz / fc; float g = db[k] + tilt * L.log2k[k + 1];
        if (slope != 0.0f) g += slope * fastLog2 (1.0f + x * x);
        if (in.family == STRINGS && far > 0.0f) { static const float near[4] = { -0.2f, 0.0f, -0.8f, -1.0f }; g += near[std::clamp (pl.ins, 0, 3)] * smoothstep (0.55f * std::log2 (hz * 0.0009f)); }   // what the recorded sections have more of, held note by note against ours
        db[k] = g;
    }
    if (in.family == STRINGS) technique::bowed (in, std::clamp (pl.ins, 0, 3), 1.0f, K, db, o); else technique::blown (in, pl.ins, K, db, o);
    dbToGains (db, o.a, K);
    for (int k = 0; k < K; ++k) { const float edge = (nyq - in.f0 * (float) (k + 1)) / (0.06f * in.sr); if (edge < 1.0f) o.a[k] *= clamp01 (edge); sumsq += o.a[k] * o.a[k]; }
    const float norm = 1.0f / std::sqrt (std::max (sumsq, 1.0e-20f));
    for (int k = 0; k < K; ++k) o.a[k] *= norm;
    for (int k = K; k < kMaxPartials; ++k) o.a[k] = 0.0f;
}

// Between two instruments: every harmonic moves on a straight line in decibels, so the resonances of
// one turn into those of the other instead of the two sounds overlapping.
inline void morphSpectra (const SpecOut& a, const SpecOut& b, float x, SpecOut& o)
{
    const int K = std::max (a.K, b.K);
    float sumsq = 0.0f;
    for (int k = 0; k < K; ++k)
    {
        const float la = fastLog2 (std::max (k < a.K ? a.a[k] : 0.0f, 3.0e-5f)), lb = fastLog2 (std::max (k < b.K ? b.a[k] : 0.0f, 3.0e-5f));
        const float v = fastExp2 (lerpf (la, lb, x));
        o.a[k] = v; sumsq += v * v;
    }
    const float norm = 1.0f / std::sqrt (std::max (sumsq, 1.0e-12f));
    for (int k = 0; k < K; ++k) o.a[k] *= norm;
    for (int k = K; k < kMaxPartials; ++k) o.a[k] = 0.0f;
    o.K = K;
    o.levelDb = lerpf (a.levelDb, b.levelDb, x); o.noise = lerpf (a.noise, b.noise, x); o.vibScale = lerpf (a.vibScale, b.vibScale, x);
    o.airTop = lerpf (a.airTop, b.airTop, x); o.toneDb = lerpf (a.toneDb, b.toneDb, x); o.airMin = lerpf (a.airMin, b.airMin, x); o.airRing = lerpf (a.airRing, b.airRing, x); o.airOpen = lerpf (a.airOpen, b.airOpen, x);
}

// ---------------------------------------------------------------- throat singing: which overtone a key picks
// The harmonic of the drone (5th to 16th) closest to the key. The tune keeps its shape: the distance in
// octaves between the keys and the overtones stays what it was (shift), as long as the range allows.
inline int overtoneFor (float droneHz, float keyHz, int& shift, bool fresh)
{
    int best = 8, bestOct = 0; float bestD = 1.0e9f;
    for (int h = 5; h <= 16; ++h)
    {
        const float c = std::log2 (droneHz * (float) h / keyHz);
        const int oct = (int) std::round (c);
        float d = std::fabs (c - (float) oct) + (h > 13 || h < 6 ? 0.03f : 0.0f);
        // the first note of a tune starts in the middle of the range, so it can go both ways
        d += fresh ? 0.03f * std::fabs (std::log2 ((float) h / 8.5f)) : 0.3f * (float) std::abs (oct - shift);
        if (d < bestD) { bestD = d; best = h; bestOct = oct; }
    }
    if (! fresh && bestD > 0.2f) return overtoneFor (droneHz, keyHz, shift, true);   // out of reach that way: start over
    if (fresh) shift = bestOct;
    return best;
}
} // namespace sk::world
