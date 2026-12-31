// Offline test: renders a short phrase through the engine, checks for NaN / Inf / denormal
// trouble, reports peak, RMS and real-time factor, and writes a WAV to listen to.
//   render <out.wav> [scenario] [sampleRate] [blockSize]
#include "../Source/engine/Engine.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <array>
#include <string>
#include <vector>
#if defined(__SSE__) || defined(_M_X64)
 #include <xmmintrin.h>
#endif

using namespace sk;

static void writeWav (const char* path, const std::vector<float>& L, const std::vector<float>& R, int sr)
{
    FILE* f = std::fopen (path, "wb");
    if (! f) return;
    const uint32_t n = (uint32_t) L.size(), dataBytes = n * 2 * 3;
    auto u32 = [&] (uint32_t v) { std::fwrite (&v, 4, 1, f); };
    auto u16 = [&] (uint16_t v) { std::fwrite (&v, 2, 1, f); };
    std::fwrite ("RIFF", 1, 4, f); u32 (36 + dataBytes); std::fwrite ("WAVEfmt ", 1, 8, f);
    u32 (16); u16 (1); u16 (2); u32 ((uint32_t) sr); u32 ((uint32_t) sr * 6); u16 (6); u16 (24);
    std::fwrite ("data", 1, 4, f); u32 (dataBytes);
    for (uint32_t i = 0; i < n; ++i)
        for (float x : { L[i], R[i] })
        {
            const int v = (int) std::lround (std::fmax (-1.0, std::fmin (1.0, (double) x)) * 8388607.0);
            const uint8_t b[3] = { (uint8_t) (v & 255), (uint8_t) ((v >> 8) & 255), (uint8_t) ((v >> 16) & 255) };
            std::fwrite (b, 1, 3, f);
        }
    std::fclose (f);
}

struct Ev { double t; uint8_t s, a, b; };

int main (int argc, char** argv)
{
#if defined(__SSE__) || defined(_M_X64)
    _mm_setcsr (_mm_getcsr() | 0x8040);   // flush denormals, like the plugin does
#endif
    const char* out = argc > 1 ? argv[1] : "render.wav";
    const std::string scen = argc > 2 ? argv[2] : "chords";
    const int sr = argc > 3 ? std::atoi (argv[3]) : 48000;
    const int block = argc > 4 ? std::atoi (argv[4]) : 256;

    Engine e;
    e.prepare (sr, block);
    Settings st; st.quality = 1;
    FigurePatterns figs {}; MorphTarget morph {}; own::Recipes recipes;
    if (std::getenv ("NOLIM")) st.safeLimiter = false;
    if (std::getenv ("MPE")) st.mpe = 1;
    if (const char* ra = std::getenv ("READ")) st.readAhead = std::atoi (ra);   // 0 off, 1 memory, 2 half a second, 3 one second
    std::vector<Ev> ev;
    double len = 14.0;
    auto chord = [&] (double t0, double t1, std::initializer_list<int> notes, int vel = 96, int chan = 0)
    {
        for (int n : notes) { ev.push_back ({ t0, (uint8_t) (0x90 | chan), (uint8_t) n, (uint8_t) vel }); ev.push_back ({ t1, (uint8_t) (0x80 | chan), (uint8_t) n, 64 }); }
    };
    auto setP = [&] (const char* id, float v) { e.setParam (paramIndex (id), v); };
    struct Timed { double t; int p; float v; }; std::vector<Timed> timed;   // settings that change on the way
    auto at = [&] (double t0, const char* id, float v) { timed.push_back ({ t0, paramIndex (id), v }); };

    if (scen == "chords")
    {
        chord (0.2, 3.2, { 48, 55, 64, 67 });
        chord (3.2, 6.2, { 45, 57, 60, 64 });
        chord (6.2, 9.2, { 41, 57, 60, 65, 69 });
        chord (9.2, 11.5, { 43, 55, 62, 67, 71 });
    }
    else if (scen == "tutti")
    {
        setP ("size", 1.0f); setP ("dyn", 0.95f); setP ("style", 1);
        chord (0.2, 4.0, { 36, 48, 55, 60, 64, 67, 72, 76 }, 127);
        chord (4.0, 8.0, { 41, 53, 60, 65, 69, 72, 77, 81 }, 127);
        len = 11.0;
    }
    else if (scen == "techniques")
    {
        // strings: tremolo sul pont, then pizzicato, then harmonics; brass harmon mute
        for (int s = 0; s < 5; ++s) { setP ((std::string ("t_") + "v1").c_str(), 0); }
        const char* str[5] = { "v1", "v2", "va", "vc", "cb" };
        for (auto id : str) { setP ((std::string ("t_") + id).c_str(), 3); setP ((std::string ("tp_") + id).c_str(), 0.9f); }
        chord (0.2, 3.0, { 50, 57, 62, 66 });
        len = 3.6;
    }
    else if (scen == "pizz")
    {
        const char* str[5] = { "v1", "v2", "va", "vc", "cb" };
        for (auto id : str) setP ((std::string ("t_") + id).c_str(), 5);
        for (int i = 0; i < 8; ++i) chord (0.2 + i * 0.4, 0.5 + i * 0.4, { 48 + (i % 4) * 2, 55 + (i % 3), 64 + (i % 2) * 3 });
        len = 5.0;
    }
    else if (scen == "mpe" || scen == "mpe-auto")
    {
        st.mpe = scen == "mpe" ? 1 : 0;
        // two notes on member channels with slides, pressure and bends
        ev.push_back ({ 0.1, 0xB1, 74, 64 }); ev.push_back ({ 0.1, 0xD1, 30, 0 });
        ev.push_back ({ 0.11, 0x91, 60, 90 });
        ev.push_back ({ 0.1, 0xB2, 74, 64 }); ev.push_back ({ 0.12, 0x92, 67, 80 });
        for (int i = 0; i < 200; ++i)
        {
            const double t = 0.2 + i * 0.02;
            const int pr = (int) (30 + 90 * std::sin (i * 0.03) * std::sin (i * 0.03));
            ev.push_back ({ t, 0xD1, (uint8_t) pr, 0 });
            ev.push_back ({ t, 0xB1, 74, (uint8_t) (64 + 60 * std::sin (i * 0.05)) });
            const int bend = 8192 + (int) (i > 100 ? std::min (1.0, (i - 100) / 60.0) * 8192 * 2.0 / 48.0 * 1.0 : 0); // +2 semis
            ev.push_back ({ t, 0xE2, (uint8_t) (std::min (16383, bend) & 127), (uint8_t) (std::min (16383, bend) >> 7) });
        }
        ev.push_back ({ 4.5, 0x81, 60, 100 }); ev.push_back ({ 4.6, 0x82, 67, 30 });
        len = 7.0;
    }
    else if (scen == "mpe-dense")
    {
        // a Seaboard-like stream: five notes, each sending bend, pressure and slide every millisecond
        st.mpe = 0;
        for (int v = 0; v < 5; ++v)
        {
            const uint8_t c = (uint8_t) (1 + v);
            ev.push_back ({ 0.1 + v * 0.01, (uint8_t) (0x90 | c), (uint8_t) (55 + v * 4), 90 });
            for (int i = 0; i < 4000; ++i)
            {
                const double t = 0.12 + i * 0.001;
                const int bend = 8192 + (int) (300 * std::sin (i * 0.004 + v));
                ev.push_back ({ t, (uint8_t) (0xE0 | c), (uint8_t) (bend & 127), (uint8_t) (bend >> 7) });
                ev.push_back ({ t, (uint8_t) (0xD0 | c), (uint8_t) (60 + 40 * std::sin (i * 0.002 + v)), 0 });
                ev.push_back ({ t, (uint8_t) (0xB0 | c), 74, (uint8_t) (64 + 50 * std::sin (i * 0.003 + v)) });
            }
            ev.push_back ({ 4.2, (uint8_t) (0x80 | c), (uint8_t) (55 + v * 4), 64 });
        }
        len = 5.5;
    }
    else if (scen == "drone")
    {
        // a bourdon held under a legato line: overlapping notes, then small gaps, then a real gap
        setP ("legato", 1); setP ("size", 0.72f);
        ev.push_back ({ 0.2, 0x90, 48, 90 }); ev.push_back ({ 7.0, 0x80, 48, 64 });
        const int mel[] = { 64, 65, 67, 69, 67, 65, 64, 62 };
        double t = 1.6;
        for (int i = 0; i < (std::getenv ("DRONEONLY") ? 0 : 8); ++i)
        {
            const double len = 0.5;
            double off = t + len + (i < 3 ? 0.04 : -0.0);     // first notes overlap the next by 40 ms
            if (i >= 3 && i < 6) off = t + len - 0.03;        // then small 30 ms gaps
            ev.push_back ({ t, 0x90, (uint8_t) mel[i], 85 }); ev.push_back ({ off, 0x80, (uint8_t) mel[i], 64 });
            t += (i == 5) ? len + 0.45 : len;                 // and one obvious gap (about 450 ms)
        }
        len = 8.0;
    }
    else if (scen == "gaps")
    {
        // one line: overlaps, small gaps (legato) and obvious gaps (new notes)
        setP ("legato", 1); setP ("size", 0.5f);
        const double gaps[] = { -0.04, -0.04, 0.03, 0.06, 0.09, 0.3, 0.5 };
        double t = 0.2; int note = 60;
        for (int i = 0; i < 7; ++i)
        {
            ev.push_back ({ t, 0x90, (uint8_t) note, 85 }); ev.push_back ({ t + 0.45, 0x80, (uint8_t) note, 64 });
            t += 0.45 + gaps[i]; note += (i % 2 ? -3 : 5);
        }
        ev.push_back ({ t, 0x90, (uint8_t) note, 85 }); ev.push_back ({ t + 0.6, 0x80, (uint8_t) note, 64 });
        len = t + 1.8;
    }
    else if (scen == "brass")
    {
        // brass from pp to ff: the brass sections soloed if SOLO is set
        setP ("size", 1.0f); setP ("mode", 0);
        chord (0.2, 5.6, { 46, 53, 58, 62, 65 }, 100);
        for (int i = 0; i <= 50; ++i) ev.push_back ({ 0.3 + i * 0.1, 0xB0, 1, (uint8_t) (10 + i * 2.3) });
        len = 6.5;
    }
    else if (scen == "harm")
    {
        setP ("harm", 3); setP ("size", 0.8f); setP ("key", 3);   // D major, full harmony
        const int mel[] = { 66, 69, 71, 69, 66, 64, 62 };
        for (int i = 0; i < 7; ++i) { ev.push_back ({ 0.2 + i * 0.6, 0x90, (uint8_t) mel[i], 90 }); ev.push_back ({ 0.2 + i * 0.6 + 0.62, 0x80, (uint8_t) mel[i], 64 }); }
        len = 5.5;
    }
    else if (scen == "counter")
    {
        setP ("ctr", 3); setP ("ctrrate", 1); setP ("ctrmove", 0.7f); setP ("size", 0.75f);
        chord (0.2, 2.2, { 48, 55, 64, 67 });
        chord (2.2, 4.2, { 45, 52, 60, 64 });
        chord (4.2, 6.2, { 41, 48, 57, 60 });
        len = 7.0;
    }
    else if (scen == "figures")
    {
        setP ("fig_v1", 1); setP ("fdiv_v1", 3); setP ("flen_v1", 0.35f);       // pulse in 16ths
        setP ("fig_vc", 3); setP ("fdiv_vc", 3);                                  // gallop
        setP ("fig_va", 5); setP ("fdiv_va", 1);                                  // arpeggio in 8ths
        setP ("fig_br", 4); setP ("fdiv_br", 1); setP ("size", 0.8f);             // syncopated brass
        setP ("fswing", 0.3f);
        if (std::getenv ("FIGALL")) { setP ("fig_v2", 1); setP ("fdiv_v2", 3); setP ("fig_cb", 2); setP ("fdiv_cb", 1); setP ("fig_ww", 2); setP ("fdiv_ww", 1); setP ("mix", 0.1f); }
        chord (0.0, 4.0, { 50, 57, 62, 65, 69 });
        len = 5.0;
    }
    else if (scen == "texture")
    {
        // chord motion: violins flutter over flautando, violas alternate, celli glide, violins II ping
        // harmonics, winds alternate, horns lip-trill; the bow wanders
        setP ("size", 0.8f); setP ("cmspeed", 0.55f);
        setP ("cm_v1", 2); setP ("t_v1", 1); setP ("ta_v1", 0.7f); setP ("cd_v1", 0.7f); setP ("cw_v1", 0.6f);
        setP ("cm_v2", 5); setP ("cd_v2", 0.6f);
        setP ("cm_va", 3); setP ("cd_va", 0.8f);
        setP ("cm_vc", 4); setP ("cd_vc", 0.6f);
        setP ("cm_ww", 3); setP ("cd_ww", 0.5f); setP ("cw_ww", 0.5f);
        setP ("cm_br", 1); setP ("cd_br", 0.5f);
        chord (0.2, 4.2, { 48, 55, 64, 67, 71 });
        chord (4.2, 8.2, { 45, 52, 60, 64, 69 });
        len = 9.0;
    }
    else if (scen == "smarttrill")
    {
        // trills follow the chord: C major then A minor 7, then one note (trills up the scale)
        setP ("t_v1", 6); setP ("t_v2", 7); setP ("t_ww", 5); setP ("size", 0.6f);
        chord (0.2, 2.4, { 48, 55, 64, 67, 72 });
        chord (2.4, 4.6, { 45, 52, 60, 64, 67 });
        chord (4.6, 6.4, { 62 });
        len = 7.0;
    }
    else if (scen == "synth")
    {
        // the synth side: a saw string machine with chorus, then a filter-enveloped pulse ostinato
        setP ("character", 1.0f); setP ("wave", 0); setP ("chorus", 0.6f); setP ("cutoff", 0.75f); setP ("reso", 0.3f);
        chord (0.2, 3.2, { 48, 55, 64, 67, 71 });
        chord (3.4, 7.0, { 45, 52, 60, 64, 69 });
        ev.push_back ({ 3.3, 0xF1, 0, 0 });   // harness: switch to the pluck setting below
        len = 8.0;
    }
    else if (scen == "current")
    {
        // everything the synth page can do, one after the other while a chord is held: layers, the path between
        // waves, harmonics that stretch, scatter and arrive, every filter, worn circuits, sections of their own
        setP ("character", 1.0f); setP ("wspread", 0.6f); setP ("fsus", 0.4f); setP ("fatt", 0.4f); setP ("reso", 0.5f); setP ("fenv", 0.4f); setP ("cutoff", 0.6f);
        for (int i = 0; i < 12; ++i)
        {
            ev.push_back ({ 0.1 + i * 1.0, 0xF5, (uint8_t) i, 0 });   // 0xF5: next set of synth settings (harness only)
            if (i % 4 == 0) chord (0.2 + i * 1.0, 2.0 + i * 1.0, { 45, 52, 60, 64, 69 }); else if (i % 2 == 0) chord (0.2 + i * 1.0, 2.0 + i * 1.0, { 38, 50, 57, 64, 69 });
        }
        len = 13.5;
    }
    else if (scen == "lifemax")
    {
        // every source of life at full, at the highest intensity
        setP ("intensity", 1.0f); setP ("breath", 1.0f); setP ("drift", 1.0f); setP ("vib", 1.0f); setP ("bowing", 1.0f); setP ("human", 1.0f); setP ("ens", 1.0f);
        chord (0.2, 6.0, { 48, 55, 64, 67, 72 });
        len = 7.0;
    }
    else if (scen == "orchestral")
    {
        setP ("character", 0.0f);
        chord (0.2, 4.0, { 48, 55, 64, 67, 72 });
        len = 5.0;
    }
    else if (scen == "rolled")
    {
        // chords as hands play them: notes a few milliseconds apart, released unevenly, a note added
        // on top while the rest is held, then one taken away
        setP ("size", 0.75f);
        const int c1[] = { 48, 55, 64, 67 };
        for (int i = 0; i < 4; ++i) { ev.push_back ({ 0.2 + i * 0.018, 0x90, (uint8_t) c1[i], 90 }); ev.push_back ({ 2.6 + i * 0.025, 0x80, (uint8_t) c1[i], 64 }); }
        ev.push_back ({ 1.2, 0x90, 72, 90 }); ev.push_back ({ 2.0, 0x80, 72, 64 });
        const int c2[] = { 45, 52, 60, 64 };
        for (int i = 0; i < 4; ++i) { ev.push_back ({ 2.62 + i * 0.022, 0x90, (uint8_t) c2[i], 90 }); ev.push_back ({ 4.6 + i * 0.02, 0x80, (uint8_t) c2[i], 64 }); }
        len = 5.6;
    }
    else if (scen == "direct")
    {
        // arranger off: a scale up the keyboard hands over from section to section, then a chord
        // under a dynamics swell brings in the winds and brass
        setP ("arranger", 1); setP ("zones", 0); setP ("orch", 0); setP ("layers", 0.8f); setP ("size", 0.8f);
        ev.push_back ({ 0.05, 0xB0, 1, 50 });
        double t = 0.2;
        for (int n = 31; n <= 96; n += 2) { ev.push_back ({ t, 0x90, (uint8_t) n, 90 }); ev.push_back ({ t + 0.17, 0x80, (uint8_t) n, 64 }); t += 0.15; }
        chord (t + 0.4, t + 5.4, { 43, 55, 62, 67, 71, 74 });
        for (int i = 0; i <= 40; ++i) ev.push_back ({ t + 0.5 + i * 0.1, 0xB0, 1, (uint8_t) (20 + i * 2.6) });
        len = t + 6.5;
    }
    else if (scen == "direct-split")
    {
        setP ("arranger", 1); setP ("zones", 1); setP ("orch", 5); setP ("split", 0.5f); setP ("layers", 0.0f);
        chord (0.2, 3.0, { 41, 48, 65, 69, 72 });
        chord (3.0, 5.0, { 43, 50, 67, 71, 74 });
        len = 6.0;
    }
    else if (scen == "custom")
    {
        // drawn figures: violins I play a custom rhythm with accents; celli follow dynamics
        setP ("fig_v1", 7); setP ("fdiv_v1", 3); setP ("flen_v1", 0.4f); setP ("faccent", 0.8f);
        figs.steps[0] = 0b1011010110110101; figs.accents[0] = 0b0001000000010001;
        setP ("fig_vc", 1); setP ("fdiv_vc", 1); setP ("fdyn", 0.6f);
        chord (0.0, 6.0, { 50, 57, 62, 65, 69 });
        for (int i = 0; i <= 50; ++i) ev.push_back ({ 0.5 + i * 0.1, 0xB0, 1, (uint8_t) (20 + i * 2.1) });
        len = 6.5;
    }
    else if (scen == "morph")
    {
        // preset morph: B is darker, bigger and in the cathedral; the knob sweeps A -> B
        morph.valid = true;
        for (int i = 0; i < NUM_PARAMS; ++i) morph.v[i] = paramDefs()[(size_t) i].def;
        morph.v[paramIndex ("color")] = 0.1f; morph.v[paramIndex ("size")] = 1.0f; morph.v[paramIndex ("room")] = 2.0f; morph.v[paramIndex ("t_v1")] = 2.0f;
        chord (0.2, 6.0, { 48, 55, 64, 67 });
        for (int i = 0; i <= 40; ++i) ev.push_back ({ 1.0 + i * 0.1, 0xF0, (uint8_t) i, 40 });   // 0xF0: set morph (harness only)
        len = 7.0;
    }
    else if (scen == "keyswitch")
    {
        st.keyswitchStart = 12;
        chord (0.2, 5.5, { 48, 55, 64, 67 });
        ev.push_back ({ 1.5, 0x90, 15, 100 }); ev.push_back ({ 1.6, 0x80, 15, 0 });   // pizzicato
        ev.push_back ({ 2.6, 0x90, 18, 100 }); ev.push_back ({ 2.7, 0x80, 18, 0 });   // trill, half step
        ev.push_back ({ 3.8, 0x90, 14, 100 }); ev.push_back ({ 3.9, 0x80, 14, 0 });   // tremolo
        ev.push_back ({ 4.6, 0x90, 12, 100 }); ev.push_back ({ 4.7, 0x80, 12, 0 });   // normale
        len = 6.5;
    }
    else if (scen == "trills")
    {
        for (const char* id : { "v1", "v2", "va", "vc", "cb" }) setP ((std::string ("t_") + id).c_str(), 7);
        setP ("t_ww", 5); setP ("t_br", 7); setP ("size", 0.85f);
        chord (0.2, 3.5, { 50, 57, 62, 66, 69 });
        len = 4.5;
    }
    else if (scen == "rise")
    {
        setP ("shape", 6); setP ("spread", 0.7f); setP ("size", 0.85f);
        chord (0.2, 3.5, { 48, 55, 60, 64, 67 }, 110);
        len = 5.0;
    }
    else if (scen == "shorts")
    {
        setP ("shorts", 0.9f); setP ("size", 0.7f);
        for (int i = 0; i < 16; ++i) chord (0.2 + i * 0.214, 0.2 + i * 0.214 + 0.09, { 48, 55, 64 + (i % 4 == 0 ? 3 : 0) }, i % 4 == 0 ? 120 : 90);
        len = 4.5;
    }
    else if (scen == "rip")
    {
        setP ("t_br", 7); setP ("size", 0.9f); setP ("dyn", 0.8f);
        chord (0.2, 2.0, { 48, 55, 60, 64 }, 120);
        chord (2.4, 4.0, { 50, 57, 62, 65 }, 120);
        len = 5.0;
    }
    else if (scen == "divisi")
    {
        setP ("size", 1.0f); setP ("mode", 1);
        chord (0.2, 2.5, { 52, 55, 59, 62, 64, 67, 71, 74, 76 });
        len = 3.0;
    }
    else if (scen == "legato")
    {
        setP ("legato", 1); setP ("glide", 0.5f);
        int line[] = { 60, 62, 64, 65, 67, 65, 64, 62, 60 };
        for (int i = 0; i < 9; ++i) chord (0.2 + i * 0.5, 0.2 + (i + 1) * 0.5 + 0.02, { line[i] });
        chord (0.2, 4.9, { 48 });
        len = 7.0;
    }
    auto lines = [&] (double t, std::initializer_list<std::array<int, 2>> steps, double q)
    {   // two voices, legato, hands a few milliseconds apart
        int i = 0;
        for (const auto& st : steps) { chord (t + 0.004 * (i % 3), t + q + 0.05, { st[0] }, 92); chord (t + 0.012 - 0.005 * (i % 4), t + q + 0.04, { st[1] }, 88); t += q; ++i; }
    };
    if (scen == "thirds") { lines (0.2, { { 76, 72 }, { 77, 74 }, { 79, 76 }, { 81, 77 }, { 79, 76 }, { 77, 74 }, { 76, 72 }, { 74, 71 }, { 76, 72 } }, 0.5); len = 7.0; }
    if (scen == "chinese" || scen == "mongolian")
    {
        setP ("world", scen == "chinese" ? 1 : 2); setP ("size", 0.9f); setP ("dyn", 0.65f); setP ("idiom", 0.7f);
        chord (0.2, 3.2, { 38, 45, 50, 57, 62, 66, 69 });
        lines (3.2, { { 74, 69 }, { 76, 71 }, { 78, 74 }, { 81, 78 }, { 78, 74 }, { 76, 71 }, { 74, 69 } }, 0.55);
        chord (3.2, 7.0, { 43, 50, 59 });
        chord (7.1, 10.0, { 38, 50, 57, 62, 66, 74 }, 118);
        setP ("t_lb", 1);   // the plucked players roll
        len = 13.0;
    }
    if (scen == "choir" || scen == "balkan" || scen == "north" || scen == "indian" || scen == "mideast" || scen == "irish" || scen == "korean" || scen == "medieval" || scen == "parlour" || scen == "electric" || scen == "carpathian")
    {
        const int w = scen == "choir" ? 3 : scen == "balkan" ? 4 : scen == "north" ? 5 : scen == "indian" ? 6 : scen == "mideast" ? 7 : scen == "irish" ? 8 : scen == "korean" ? 9 : scen == "medieval" ? 10 : scen == "parlour" ? 11 : scen == "electric" ? 12 : 13;
        setP ("world", (float) w); setP ("size", 0.9f); setP ("dyn", 0.65f); setP ("idiom", 0.7f);
        if (w == 5) setP ("tscale", 9); if (w == 6) setP ("tscale", 23); if (w == 7) setP ("tscale", 12);
        if (w == 8) { setP ("tscale", 35); setP ("lilt", 0.6f); } if (w == 9) setP ("tscale", 36); if (w == 10) { setP ("tscale", 37); setP ("drones", 1); }
        if (w >= 11) setP ("soloist", 1);
        if (w == 13) setP ("drones", 1);
        setP ("troot", 2);
        chord (0.2, 3.2, { 38, 45, 50, 57, 62, 66, 69 });
        lines (3.2, { { 74, 69 }, { 76, 71 }, { 78, 74 }, { 81, 78 }, { 78, 74 }, { 76, 71 }, { 74, 69 } }, 0.55);
        chord (3.2, 7.0, { 43, 50, 59 });
        chord (7.1, 10.0, { 38, 50, 57, 62, 66, 74 }, 118);
        setP ("t_lb", 1);
        len = 13.0;
    }
    if (scen == "session")
    {   // everyone on one tune, each in their own way; banjo and bouzouki triplets, pipes with drones, a jig figure underneath
        setP ("world", 8); setP ("arranger", 1); setP ("zones", 2); setP ("size", 0.5f); setP ("hetero", 0.8f); setP ("idiom", 0.9f); setP ("lilt", 0.8f);
        setP ("in_vc", 60); setP ("in_cb", 61); setP ("fig_lb", 5); setP ("fdiv_lb", 2);
        chord (0.2, 11.0, { 50 });
        const int jig[] = { 74, 71, 74, 78, 76, 74, 71, 69, 66, 69, 71, 74, 76, 78, 76, 74, 71, 69, 74, 74, 74, 62 };
        double t = 0.6; for (int i = 0; i < 22; ++i) { const double q = i % 7 == 6 ? 0.9 : 0.35; chord (t, t + q + (i == 18 || i == 19 ? -0.02 : 0.03), { jig[i] }, 98); t += q; }
        len = 14.0;
    }
    if (scen == "longnotes" || scen == "quiet")
    {   // held chords that change by themselves, and the quiet techniques one after the other
        const char* ids[9] = { "v1", "v2", "va", "vc", "cb", "ww", "br", "tp", "lb" };
        setP ("size", 0.8f);
        if (scen == "longnotes") { setP ("lnamt", 0.9f); setP ("lnspeed", 0.8f); for (int s = 0; s < 9; ++s) setP ((std::string ("ln_") + ids[s]).c_str(), (float) (1 + s % 5)); chord (0.2, 12.0, { 45, 57, 64, 69, 73 }); chord (12.2, 19.0, { 41, 57, 65, 69, 72 }); len = 22.0; }
        else
        {
            static const int st[7] = { 9, 10, 11, 12, 13, 0, 0 }, wt[7] = { 2, 7, 9, 0, 1, 8, 9 }, bt[7] = { 8, 8, 0, 0, 0, 9, 0 };
            for (int k = 0; k < 7; ++k)
            {
                for (int s = 0; s < 9; ++s) at (0.05 + 3.0 * k, (std::string ("t_") + ids[s]).c_str(), (float) (s < 5 ? st[k] : s == 5 ? wt[k] : bt[k]));
                chord (0.2 + 3.0 * k, 2.8 + 3.0 * k, { 45, 57, 64, 69, 73 + k % 2 });
            }
            len = 23.0;
        }
    }
    if (scen == "mods")
    {   // everything that can move something, everything it can be set to
        setP ("size", 0.7f); setP ("character", 0.75f); setP ("cutoff", 0.5f); setP ("lfo1_retrig", 1); setP ("lfo2_retrig", 2); setP ("lfo2_shape", 6); setP ("lfo3_sync", 10); setP ("lfo4_shape", 3); setP ("lfo4_smooth", 0.6f); setP ("lfo4_phase", 0.25f);
        setP ("env1_loop", 1); setP ("env1_s", 0.1f); setP ("env2_wait", 0.25f); setP ("env2_bend", 0.85f); setP ("env3_bend", 0.15f); setP ("step_rate", 6); setP ("step_len", 5); setP ("step_spread", 0.7f); setP ("turns_n", 1);
        static const int roots[4] = { 50, 46, 43, 45 };
        for (int k = 0; k < 4; ++k) { const double t = 0.2 + 3.0 * k; chord (t, t + 2.8, { roots[k], roots[k] + 7, roots[k] + 16, roots[k] + 23 }); for (int j = 0; j < 8; ++j) chord (t + 0.3 * j, t + 0.3 * j + 0.27, { 74 + (j * 5) % 12 }); }
        for (int i = 0; i <= 60; ++i) { at (0.5 + 0.15 * i, "macro1", (float) (i % 21) / 20.0f); at (0.55 + 0.15 * i, "macro3", 1.0f - (float) (i % 31) / 30.0f); ev.push_back ({ 0.4 + 0.15 * i, 0xB0, 1, (uint8_t) (i * 2) }); }
        at (6.0, "dice_spread", 1.0f); at (6.0, "lfo1_spread", 0.0f); at (7.0, "step_len", 14); at (8.0, "env1_loop", 0); at (9.0, "lfo2_smooth", 0.4f);
        len = 15.0;
    }
    if (scen == "fingers")
    {   // a Seaboard: every finger by itself, with all five dimensions
        st.mpe = 1; setP ("size", 0.6f); setP ("character", 0.6f); setP ("cutoff", 0.55f); setP ("lfo1_rate", 0.7f);
        const int keys[4] = { 50, 57, 64, 69 };
        for (int i = 0; i < 4; ++i)
        {
            const uint8_t c = (uint8_t) (1 + i); const double t0 = 0.2 + 0.7 * i, t1 = 8.0 + 0.4 * i;
            ev.push_back ({ t0 - 0.002, (uint8_t) (0xE0 | c), 0, 64 }); ev.push_back ({ t0 - 0.002, (uint8_t) (0xB0 | c), 74, (uint8_t) (40 + 15 * i) }); ev.push_back ({ t0 - 0.001, (uint8_t) (0xD0 | c), 30, 0 });
            ev.push_back ({ t0, (uint8_t) (0x90 | c), (uint8_t) keys[i], (uint8_t) (60 + 15 * i) });
            for (double t = t0 + 0.1; t < t1; t += 0.02)
            {
                const double u = t - t0; const int b = 8192 + (int) (8191.0 / 48.0 * (i == 1 ? 0.4 * std::sin (u * 34.0) * std::min (1.0, u / 3.0) : i == 2 ? std::min (2.0, 0.4 * u) : 0.0));
                ev.push_back ({ t, (uint8_t) (0xE0 | c), (uint8_t) (b & 127), (uint8_t) (b >> 7) }); ev.push_back ({ t, (uint8_t) (0xD0 | c), (uint8_t) std::clamp ((int) (64 + 60 * std::sin (u * (0.6 + 0.2 * i))), 0, 127), 0 });
                ev.push_back ({ t, (uint8_t) (0xB0 | c), 74, (uint8_t) std::clamp ((int) (40 + 15 * i + 45 * std::sin (u * 0.9 + i)), 0, 127) });
            }
            ev.push_back ({ t1, (uint8_t) (0x80 | c), (uint8_t) keys[i], (uint8_t) (20 + 35 * i) });
        }
        len = 13.0;
    }
    if (scen == "open")
    {   // the open fader: up and down slowly, a push, back to their own time, over everything that follows it
        const char* ids[9] = { "v1", "v2", "va", "vc", "cb", "ww", "br", "tp", "lb" };
        setP ("size", 0.8f); setP ("lnamt", 0.8f);
        static const int kinds[4][9] = { { 8, 8, 8, 8, 4, 8, 8, 8, 8 }, { 1, 2, 5, 6, 1, 2, 5, 6, 1 }, { 7, 2, 2, 7, 6, 7, 1, 7, 4 }, { 0, 0, 0, 0, 0, 0, 0, 0, 0 } };
        for (int k = 0; k < 4; ++k)
        {
            const double t = 6.0 * k;
            for (int s = 0; s < 9; ++s) at (t + 0.05, (std::string ("ln_") + ids[s]).c_str(), (float) kinds[k][s]);
            if (k == 3) { at (t + 0.05, "t_v1", 3); at (t + 0.05, "t_v2", 12); at (t + 0.05, "t_va", 6); at (t + 0.05, "t_vc", 14); at (t + 0.05, "t_ww", 5); at (t + 0.05, "t_br", 7); at (t + 0.05, "t_tp", 3); at (t + 0.05, "t_lb", 3); }
            chord (t + 0.2, t + 5.6, { 45, 57, 64, 69, 73 + k % 2 });
            for (int i = 0; i <= 25; ++i) { at (t + 0.6 + 0.09 * i, "open", (float) i / 25.0f); at (t + 3.2 + 0.05 * i, "open", 1.0f - (float) i / 25.0f); }
            for (int i = 0; i <= 5; ++i) at (t + 4.7 + 0.02 * i, "open", 0.18f * (float) i);
            if (k == 1) { at (t + 5.1, "openby", 0.0f); at (t + 5.1, "open", 0.0f); }
            if (k == 0) { at (t + 5.8, "fogway", 1); at (t + 5.8, "fogstep", 2); }
        }
        len = 26.0;
    }
    if (scen == "added")
    {   // notes added one after the other to a chord that is held: with the arranger, without it, and to a harp
        setP ("size", 0.7f);
        for (int k = 0; k < 3; ++k)
        {
            const double t = 7.0 * k; at (t, "arranger", k == 1 ? 1.0f : 0.0f); if (k == 2) { at (t, "in_vc", (float) (world::HARP + 1)); at (t, "legato", 0); }
            chord (t + 0.2, t + 6.4, { 48, 55, 64 }); const int more[5] = { 67, 71, 74, 60, 79 }; for (int i = 0; i < 5; ++i) chord (t + 1.6 + 0.8 * i, t + 6.4, { more[i] });
        }
        len = 23.0;
    }
    if (scen == "audition")
    {   // one instrument by itself in between, one after the other, and back to the orchestra
        setP ("size", 0.7f); setP ("ln_v1", 1); setP ("character", 0.8f); own::Recipes r;
        for (int k = 0; k < 4; ++k) { auto& o = r[(size_t) k]; o.on = true; o.source.id = k == 3 ? world::PIPA : world::ERHU; o.body.id = world::SOLO_CELLO; o.habits.id = world::HAEGEUM; if (k == 1) { o.body2.id = world::SOPRANO; o.bodyMix = 0.6f; o.habits2.id = world::BANSURI; o.habitMix = 0.7f; } if (k >= 2) o.bare = o.plain = true; }
        e.pushOwn (r); chord (0.2, 1.8, { 48, 55, 64 });
        const int ids[] = { world::ERHU, world::HARP, world::PIPES, world::SYMPHONIC, world::OWN1, world::OWN1 + 1, world::OWN1 + 2, world::OWN1 + 3 };
        for (int k = 0; k < 8; ++k) { ev.push_back ({ 2.0 + k, 0xF7, (uint8_t) ids[k], (uint8_t) ((k * 3) % 9) }); chord (2.05 + k, 2.8 + k, { 60, 64, 67 }); }
        ev.push_back ({ 10.0, 0xF7, 255, 0 }); chord (10.2, 12.0, { 48, 55, 64 }); ev.push_back ({ 12.2, 0xF7, (uint8_t) world::ERHU, 128 }); chord (12.6, 13.6, { 50, 57, 65 });
        len = 15.0;
    }
    if (scen == "bariolage")
    {   // the bow rocking over four strings, portato under it, and a melody with its tintinnabuli voice
        setP ("size", 0.5f); setP ("fig_v1", 9); setP ("fdiv_v1", 3); setP ("fig_v2", 9); setP ("fdiv_v2", 4); setP ("fig_va", 8); setP ("fig_vc", 8); setP ("fdiv_vc", 0); setP ("fig_ww", 8);
        chord (0.2, 4.0, { 50, 62, 65, 69 }); chord (4.1, 8.0, { 45, 61, 64, 69 });
        at (8.5, "harm", 4); at (8.5, "scale", 1); at (8.5, "key", 3); at (8.5, "fig_v1", 0); at (8.5, "fig_v2", 0);
        const int mel[] = { 74, 76, 77, 79, 77, 76, 74 }; for (int i = 0; i < 7; ++i) chord (9.0 + 0.8 * i, 9.0 + 0.8 * i + 0.82, { mel[i] });
        len = 17.0;
    }
    if (scen == "workshop")
    {   // instruments that don't exist, changed while they sound
        const int w[8][3] = { { world::HAEGEUM, world::SOPRANO, world::HAEGEUM }, { world::PIPA, world::SOLO_CELLO, world::ERHU }, { world::BAGPIPE, world::BAGPIPE, world::HAEGEUM }, { world::SOLO_TRUMPET, world::SITAR, world::SARANGI },
                              { world::TENOR, world::ERHU, world::BALKAN }, { world::KANTELE, world::ALTO, world::KANTELE }, { world::SOLO_FLUTE, world::SOLO_VIOLIN, world::NEY }, { world::HURDY, world::GAMBA, world::DUDUK } };
        own::Recipes r; for (int k = 0; k < 8; ++k) { auto& o = r[(size_t) k]; o.on = true; o.source.id = w[k][0]; o.body.id = w[k][1]; o.habits.id = w[k][2]; }
        e.pushOwn (r); setP ("size", 0.7f);
        const char* ids[9] = { "v1", "v2", "va", "vc", "cb", "ww", "br", "tp", "lb" };
        for (int s = 0; s < 9; ++s) setP ((std::string ("in_") + ids[s]).c_str(), (float) (world::OWN1 + s % 8 + 1));
        for (int k = 0; k < 4; ++k) { chord (0.2 + 2.0 * k, 2.1 + 2.0 * k, { 45 + k % 2 * 2, 57, 60 + k % 2 * 2, 64, 69 }); chord (0.2 + 2.0 * k, 1.2 + 2.0 * k, { 76 }); chord (1.18 + 2.0 * k, 2.1 + 2.0 * k, { 74 }); }
        recipes = r; len = 11.0;
    }
    if (scen == "ahead")
    {   // a melody over a progression that comes round, read a second ahead: breaths, swells into the changes, walk-ins
        st.readAhead = 3; setP ("size", 0.7f); setP ("foresight", 0.7f); setP ("walkin", 0.6f);
        static const int c[4][4] = { { 45, 57, 60, 64 }, { 41, 57, 60, 65 }, { 48, 55, 60, 64 }, { 43, 55, 59, 62 } }, mel[8] = { 76, 72, 77, 76, 79, 76, 74, 71 };
        for (int i = 0; i < 8; ++i) for (int n : c[i % 4]) chord (0.5 + 2.0 * i, 0.5 + 2.0 * i + (i == 3 ? 1.0 : 2.02), { n }, 80);
        for (int i = 0; i < 16; ++i) if (i != 7) chord (0.5 + i, 1.5 + i + 0.02, { mel[i % 8] }, 92);
        len = 20.0;
    }
    if (scen == "soloist")
    {   // a tenth player in front of nine orchestras, following the top note, then the newest
        setP ("size", 0.7f); setP ("soloist", 1); setP ("roomfor", 0.6f);
        for (int i = 0; i < 9; ++i)
        {
            const double t = 0.2 + 2.4 * i;
            at (t - 0.1, "world", (float) (i == 8 ? 10 : i)); if (i == 5) at (t - 0.1, "soloist", 2);
            chord (t, t + 2.36, { 50, 57, 62, 66 }, 80); chord (t, t + 0.82, { 74 }, 95); chord (t + 0.8, t + 1.62, { 78 }, 100); chord (t + 1.6, t + 2.36, { 76 }, 90);
        }
        len = 25.0;
    }
    if (scen == "tuning")
    {   // scales that aren't twelve notes, a change of tuning under a held chord, ringing and buzzing on everything
        setP ("tscale", 31); setP ("ringing", 1.0f); setP ("buzz", 1.0f); setP ("in_lb", 6);
        chord (0.2, 2.6, { 57, 58, 64, 65, 71 }); chord (2.6, 5.0, { 55, 59, 60, 66, 73 });
        chord (5.0, 9.0, { 50, 57, 62, 69 });
        for (int i = 0; i < 8; ++i) chord (5.0 + i * 0.5, 5.0 + (i + 1) * 0.5 + 0.04, { 74 + i });
        ev.push_back ({ 6.4, 0xF4, 11, 0 }); ev.push_back ({ 7.4, 0xF4, 0, 0 }); ev.push_back ({ 8.2, 0xF4, 29, 0 });
        len = 12.0;
    }
    if (scen == "worldmorph")
    {   // from the symphony orchestra to the Chinese one and back while a chord sounds, then sudden changes
        setP ("size", 0.85f); setP ("world2", 1);
        chord (0.2, 9.0, { 45, 52, 57, 61, 64, 69, 76 });
        for (int i = 0; i <= 127; ++i) { ev.push_back ({ 1.0 + i * 0.02, 0xF2, (uint8_t) i, 0 }); ev.push_back ({ 4.0 + i * 0.01, 0xF2, (uint8_t) (127 - i), 0 }); }
        ev.push_back ({ 6.0, 0xF3, 2, 0 }); ev.push_back ({ 6.6, 0xF3, 1, 0 }); ev.push_back ({ 6.7, 0xF3, 2, 0 }); ev.push_back ({ 7.6, 0xF3, 0, 0 });
        len = 11.0;
    }
    if (scen == "byhand")
    {   // an empty stage: players sit down, change and leave while notes are held, with the arranger off and on. A guqin slides along
        static const char* ids[9] = { "v1", "v2", "va", "vc", "cb", "ww", "br", "tp", "lb" }; const uint8_t nobody = (uint8_t) (world::NOBODY + 1);
        for (auto s : ids) setP ((std::string ("in_") + s).c_str(), nobody);
        setP ("arranger", 1); setP ("layers", 0); setP ("size", 0.12f); setP ("idiom", 0.8f);
        auto seat = [&] (double t, int s, int id) { ev.push_back ({ t, 0xF6, (uint8_t) s, (uint8_t) (id + 1) }); };
        chord (0.1, 1.0, { 60, 67 }); chord (1.1, 3.0, { 48, 55, 64 });
        seat (1.5, V1, world::GUQIN); seat (2.2, WW, world::DIZI);
        lines (3.2, { { 60, 45 }, { 62, 45 }, { 64, 50 }, { 67, 50 }, { 69, 48 }, { 67, 48 }, { 64, 45 }, { 62, 43 }, { 60, 36 } }, 0.5);
        seat (4.0, LB, world::BASS); seat (5.4, WW, world::NOBODY); seat (6.4, V1, world::NOBODY); seat (6.4, CB, world::SYMPHONIC - 1);
        ev.push_back ({ 8.0, 0xF6, 200, 0 }); chord (8.0, 10.0, { 36, 48, 55, 64, 71 });
        seat (8.8, V1, world::GUQIN); seat (9.2, TP, world::ERHU); chord (10.1, 12.0, { 24, 101 });
        for (auto s : { 0, 1, 2, 3, 4, 5, 6, 7, 8 }) seat (11.4, s, world::NOBODY);
        len = 13.5;
    }
    if (scen == "looseunison")
    {
        setP ("world", 1); setP ("hetero", 0.9f); setP ("size", 0.6f); setP ("arranger", 1); setP ("zones", 2);
        const int mel[] = { 69, 71, 74, 76, 74, 71, 69, 66, 69, 71 };
        for (int i = 0; i < 10; ++i) chord (0.2 + i * 0.7, 0.2 + (i + 1) * 0.7 + 0.04, { mel[i] });
        len = 10.0;
    }
    if (scen == "throat")
    {
        setP ("world", 2); setP ("size", 0.7f);
        chord (0.2, 10.0, { 50 });
        const int mel[] = { 74, 76, 78, 81, 78, 76, 74, 76, 74 };
        for (int i = 0; i < 9; ++i) chord (1.2 + i * 0.9, 1.2 + (i + 1) * 0.9 + 0.03, { mel[i] });
        len = 13.0;
    }
    if (scen == "file")
    {   // NOTES=<file>, one event per line: n <on> <off> <midi> <vel> | b <time> <semitones> | c <time> <cc> <value> | p <time> <value> <setting> | m <time> <status, hex> <byte> <byte>
        std::FILE* nf = std::fopen (std::getenv ("NOTES") ? std::getenv ("NOTES") : "", "r"); char k; double a1, a2; float a3 = 0, a4 = 90; char line[256]; len = 4.0;
        while (nf && std::fgets (line, sizeof line, nf))
        {
            char id[64]; if (line[0] == 'p' && std::sscanf (line, "p %lf %lf %63s", &a1, &a2, id) == 3) { if (paramIndex (id) >= 0) at (a1, id, (float) a2); continue; }
            if (unsigned st1, d1, d2; line[0] == 'm' && std::sscanf (line, "m %lf %x %u %u", &a1, &st1, &d1, &d2) == 4) { ev.push_back ({ a1, (uint8_t) st1, (uint8_t) d1, (uint8_t) d2 }); continue; }
            if (std::sscanf (line, "%c %lf %lf %f %f", &k, &a1, &a2, &a3, &a4) < 3) continue;
            if (k == 'n') { chord (a1, a2, { (int) a3 }, (int) a4); len = std::max (len, a2 + 3.0); }
            else if (k == 'b') { const int v = (int) std::clamp (8192.0 + a2 / 2.0 * 8191.0, 0.0, 16383.0); ev.push_back ({ a1, 0xE0, (uint8_t) (v & 127), (uint8_t) (v >> 7) }); }
            else if (k == 'c') ev.push_back ({ a1, 0xB0, (uint8_t) a2, (uint8_t) a3 });
        }
        if (nf) std::fclose (nf);
        if (const char* l = std::getenv ("LEN")) len = std::atof (l);
    }
    if (const char* sp = std::getenv ("SETP"))
    {   // SETP="mix=0,space=0.2": set any parameter by id
        std::string all = sp; size_t a = 0;
        while (a < all.size())
        {
            size_t b = all.find (',', a); if (b == std::string::npos) b = all.size();
            const std::string kv = all.substr (a, b - a); const size_t eq = kv.find ('=');
            if (eq != std::string::npos) setP (kv.substr (0, eq).c_str(), (float) std::atof (kv.c_str() + eq + 1));
            a = b + 1;
        }
    }
    if (const char* ow = std::getenv ("OWN"))
    {   // OWN="62/20/62;54/54/62,.7,.5,.5,.5,.5": instruments put together: source/body/habits as world::Id, then size, bright, noise, vibrato, start, and the second body and habits with their shares
        own::Recipes r; int k = 0;
        for (const char* q = ow; *q && k < world::kOwn; ++k)
        {
            char* e; auto& o = r[(size_t) k]; o.on = true; o.source.id = (int) std::strtol (q, &e, 10); o.body.id = (int) std::strtol (e + 1, &e, 10); o.habits.id = (int) std::strtol (e + 1, &e, 10);
            float* f[5] = { &o.size, &o.bright, &o.noise, &o.vibrato, &o.start }; for (int i = 0; i < 5 && *e == ','; ++i) *f[i] = std::strtof (e + 1, &e);
            if (*e == ',') { o.body2.id = (int) std::strtol (e + 1, &e, 10); o.bodyMix = std::strtof (e + 1, &e); }   // a second body and how much of it
            if (*e == ',') { o.habits2.id = (int) std::strtol (e + 1, &e, 10); o.habitMix = std::strtof (e + 1, &e); }
            q = *e ? e + 1 : e;
        }
        e.pushOwn (r);
    }
    if (const char* sc = std::getenv ("SCL"))
    {   // SCL="100,200,...,1200": the notes of a Scala file, in cents
        tuning::Scale t; for (const char* q = sc; *q && t.n < tuning::kScaleMax; ) { char* end; t.cents[t.n++] = std::strtof (q, &end); q = *end == ',' ? end + 1 : end; if (q == end && *q) break; }
        e.pushScale (t);
    }
    if (morph.valid) e.pushMorph (morph);
    e.pushFigures (figs);
    if (std::getenv ("WARMUP"))
    {   // play something else live first, then export: the export must come out the same as without it
        std::vector<float> wl (4096), wr (4096);
        MidiEvent on[3] = { { 0, 0x90, 62, 100 }, { 0, 0x90, 69, 100 }, { 0, 0x90, 77, 100 } };
        for (int b = 0; b < 40; ++b) e.process (wl.data(), wr.data(), 1024, b == 0 ? on : nullptr, b == 0 ? 3 : 0);
    }
    if (std::getenv ("OFFLINE")) e.setOffline (true);
    const bool multi = std::getenv ("OUTPUTS") != nullptr;
    if (multi) st.outputs = std::atoi (std::getenv ("OUTPUTS"));
    e.pushSettings (st);
    if (const char* so = std::getenv ("SOLO")) { StageLayout lay; lay.solo[std::atoi (so)] = true; e.pushStage (lay); }
    Routes rt; rt.n = scen == "file" ? 0 : 1; rt.r[0] = { SRC_LFO1, paramIndex ("color"), 0.2f };   // (a file is played as it is: it may be measured)
    if (const char* q = std::getenv ("ROUTES"))
    {   // ROUTES="lfo1>cutoff:0.3;random>wpos:-0.5:via=pressure:curve=0.4:way=1": what moves what, how far, and the finer points
        for (rt.n = 0; *q && rt.n < kMaxRoutes; )
        {
            char src[32], id[64]; float depth = 0.0f;
            if (std::sscanf (q, "%31[^>]>%63[^:]:%f", src, id, &depth) == 3 && paramIndex (id) >= 0) rt.r[rt.n++] = { srcFromId (src), paramIndex (id), depth };
            const size_t len1 = std::strcspn (q, ";"); const std::string one (q, len1); auto& last = rt.r[std::max (0, rt.n - 1)];
            if (const auto k = one.find ("via="); k != std::string::npos) last.via = srcFromId (one.substr (k + 4, one.find (':', k) - k - 4).c_str());
            if (const auto k = one.find ("curve="); k != std::string::npos) last.curve = (float) std::atof (one.c_str() + k + 6);
            if (const auto k = one.find ("way="); k != std::string::npos) last.way = std::atoi (one.c_str() + k + 4);
            q += len1; if (*q == ';') ++q;
        }
    }
    if (scen == "mods" || scen == "fingers")
    {
        auto link = [&] (int src, const char* to, float depth, int via = SRC_NONE, float curve = 0.0f, int way = 0) { if (rt.n < kMaxRoutes) rt.r[rt.n++] = { src, paramIndex (to), depth, via, curve, way, false }; };
        rt.n = 0;
        if (scen == "mods")
        {   // every modulator there is, on something the players do by themselves and on something they share
            static const char* own[8] = { "color", "vib", "cutoff", "dyn", "air", "wpos", "reso", "bowing" }; static const char* all[6] = { "mix", "chorus", "body", "decay", "lfo2_rate", "env3_d" };
            for (int k = 1; k < NUM_SRC; ++k) { link (k, own[k % 8], 0.3f, k % 5 == 0 ? (k % 2 ? (int) SRC_LFO4 : (int) SRC_MACRO1) : (int) SRC_NONE, k % 3 == 0 ? 0.5f : k % 3 == 1 ? -0.5f : 0.0f, k % 4 == 0 ? 1 + k % 2 : 0); if (k % 3 == 0) link (k, all[(k / 3) % 6], -0.25f); }
        }
        else { link (SRC_PRESSURE, "vib", 0.6f); link (SRC_MOVED, "color", 0.5f); link (SRC_LEAN, "cutoff", 0.4f); link (SRC_SHAKE, "air", 0.6f); link (SRC_LFO1, "tp_v1", 0.5f, SRC_PRESSURE, -0.4f); link (SRC_LIFT, "release", -0.5f); link (SRC_PRESSURE, "mix", 0.4f); link (SRC_SLIDE, "chorus", 0.6f, SRC_NONE, 0.0f, 2); }
    }
    e.pushRoutes (rt);
    if (const char* q = std::getenv ("CURVES"))
    {   // CURVES="0,-1,0.4;0.5,1,0;1,-1,0|...": the drawn waves of the LFOs, one after the other: x, y and bend of every point
        Curves cv; int l = 0;
        while (*q && l < kLfos)
        {
            auto& c = cv.c[l]; float x, y, b; int used = 0;
            while (c.n < 32 && std::sscanf (q, "%f,%f,%f%n", &x, &y, &b, &used) == 3) { c.x[c.n] = x; c.y[c.n] = y; c.bend[c.n] = b; ++c.n; q += used; if (*q == ';') ++q; }
            q += std::strcspn (q, "|"); if (*q == '|') { ++q; ++l; }
        }
        e.pushCurves (cv);
    }
    if (scen == "mods")
    {   // a wave drawn by hand: a corner, a jump and two bends
        Curves cv; const float x[6] = { 0.0f, 0.2f, 0.5f, 0.5f, 0.8f, 1.0f }, y[6] = { -1.0f, 0.9f, -0.2f, 1.0f, 0.1f, -1.0f }, b[6] = { 0.6f, -0.5f, 0.0f, 0.0f, 0.8f, 0.0f };
        for (auto& c : cv.c) { c.n = 6; for (int i = 0; i < 6; ++i) { c.x[i] = x[i]; c.y[i] = y[i]; c.bend[i] = b[i]; } }
        e.pushCurves (cv);
    }

    std::stable_sort (ev.begin(), ev.end(), [] (const Ev& a, const Ev& b) { return a.t < b.t; });
    const int total = (int) (len * sr);
    std::vector<float> L ((size_t) total), R ((size_t) total);
    std::vector<float> aux[2 * kNumSections];
    for (auto& a : aux) a.assign ((size_t) total, 0.0f);
    double auxE[kNumSections] {};
    int maxVoices[kNumSections] {};
    std::vector<MidiEvent> blockEv;
    size_t ei = 0;
    double busy = 0.0;
    float peak = 0.0f; double sum = 0.0; int bad = 0;
    Snapshot snap; int snaps = 0;
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = std::min (block, total - pos);
        blockEv.clear();
        for (auto& q : timed) if (q.t >= 0.0 && q.t * sr < pos + n) { e.setParam (q.p, q.v); q.t = -1.0; }
        if (scen == "workshop" && pos / block % 40 == 39)
        {   // turn the knobs, and swap one instrument for another in the middle of a chord
            const float x = 0.5f + 0.4f * std::sin (0.0004f * (float) (pos / block) * 6.0f); for (auto& o : recipes) o.size = o.bright = o.noise = x;
            if (pos / block % 400 == 399) std::swap (recipes[0], recipes[1]);
            e.pushOwn (recipes);
        }
        while (ei < ev.size() && ev[ei].t * sr < pos + n)
        {
            if (ev[ei].s == 0xF0) { e.setParam (paramIndex ("morph"), ev[ei].a / 40.0f); ++ei; continue; }
            if (ev[ei].s == 0xF7) { e.audition (ev[ei].a == 255 ? -1 : ev[ei].a, ev[ei].b & 127, (ev[ei].b & 128) != 0); ++ei; continue; }
            if (ev[ei].s == 0xF6) { if (ev[ei].a > 9) e.setParam (paramIndex ("arranger"), ev[ei].b); else e.setParam (kInIndex[ev[ei].a], ev[ei].b); ++ei; continue; }
            if (ev[ei].s == 0xF2) { e.setParam (paramIndex ("wmorph"), ev[ei].a / 127.0f); ++ei; continue; }
            if (ev[ei].s == 0xF4) { e.setParam (paramIndex ("tscale"), ev[ei].a); ++ei; continue; }
            if (ev[ei].s == 0xF3) { e.setParam (paramIndex ("world"), ev[ei].a); ++ei; continue; }
            if (ev[ei].s == 0xF5)
            {
                static const std::vector<std::pair<const char*, float>> steps[12] {
                    { { "synlay", 1 }, { "synpoint", 0.4f }, { "waveb", 8 }, { "wpos", 0.3f } }, { { "synlay", 3 }, { "ftype", 2 }, { "cutoff", 0.3f } },
                    { { "synlay", 2 }, { "stretch", 0.8f }, { "ftype", 3 }, { "cutoff", 0.5f } }, { { "scatter", 0.7f }, { "ftype", 4 }, { "wave", 12 } },
                    { { "synlay", 4 }, { "unfold", 0.3f }, { "ftype", 5 } }, { { "unfway", 2 }, { "stretch", 0.2f }, { "ftype", 6 }, { "reso", 0.9f } },
                    { { "synlay", 5 }, { "unfway", 3 }, { "ftype", 1 }, { "age", 1.0f } }, { { "faults", 1.0f }, { "sag", 1.0f }, { "wave", 24 }, { "hm7", 1.0f } },
                    { { "synlay", 0 }, { "stretch", 0.5f }, { "scatter", 0.0f }, { "unfold", 0.0f }, { "ftype", 0 } }, { { "sy_v1", 0.0f }, { "sy_vc", 0.0f }, { "wp_v2", 1.0f }, { "fc_va", 0.8f } },
                    { { "character", 0.5f }, { "sy_v1", 1.0f }, { "fe_v1", 1.0f }, { "stretch", 1.0f } }, { { "stretch", 0.0f }, { "unfway", 1 }, { "unfold", 0.5f }, { "wave", 3 } } };
                for (auto kv : steps[ev[ei].a % 12]) e.setParam (paramIndex (kv.first), kv.second);
                ++ei; continue;
            }
            if (ev[ei].s == 0xF1)
            {   // synth pluck: pulse wave, low cutoff opened by a fast filter envelope, eighth-note pulse figures
                for (auto kv : std::initializer_list<std::pair<const char*, float>> { { "wave", 2.0f }, { "cutoff", 0.3f }, { "fenv", 0.8f }, { "fdecay", 0.3f }, { "reso", 0.5f },
                                                                                      { "fig_v1", 1.0f }, { "fig_v2", 1.0f }, { "fig_va", 1.0f }, { "fdiv_v1", 3.0f }, { "fdiv_v2", 3.0f }, { "fdiv_va", 3.0f } })
                    e.setParam (paramIndex (kv.first), kv.second);
                ++ei; continue;
            }
            MidiEvent m; m.pos = std::max (0, (int) (ev[ei].t * sr) - pos); m.status = ev[ei].s; m.d1 = ev[ei].a; m.d2 = ev[ei].b;
            blockEv.push_back (m); ++ei;
        }
        e.setTransport (120.0, pos / (double) sr * 2.0, true);
        const auto t0 = std::chrono::steady_clock::now();
        if (multi)
        {
            float* outs[2 * kMaxOutputPairs] = { L.data() + pos, R.data() + pos };
            for (int a = 0; a < 2 * kNumSections; ++a) outs[2 + a] = aux[a].data() + pos;
            e.process (outs, n, blockEv.data(), (int) blockEv.size());
            for (int f = 0; f < kNumSections; ++f) for (int i = 0; i < n; ++i) auxE[f] += aux[2 * f][(size_t) (pos + i)] * aux[2 * f][(size_t) (pos + i)];
        }
        else e.process (L.data() + pos, R.data() + pos, n, blockEv.data(), (int) blockEv.size());
        ParamRequest rq[64]; const int nr = e.takeParamRequests (rq, 64);
        for (int i = 0; i < nr; ++i) { e.setParam (rq[i].index, rq[i].value); std::printf ("  t=%.2f s: %s -> %s\n", pos / (double) sr, paramDefs()[(size_t) rq[i].index].id.c_str(), formatParam (rq[i].index, rq[i].value).c_str()); }
        busy += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        for (int i = 0; i < n; ++i)
        {
            const float a = L[(size_t) (pos + i)], b = R[(size_t) (pos + i)];
            if (! std::isfinite (a) || ! std::isfinite (b)) ++bad;
            peak = std::fmax (peak, std::fmax (std::fabs (a), std::fabs (b)));
            sum += a * a + b * b;
        }
        if (e.readSnapshot (snap)) { ++snaps; for (int s = 0; s < kNumSections; ++s) maxVoices[s] = std::max (maxVoices[s], (int) snap.secVoices[s]); }
    }
    writeWav (out, L, R, sr);
    if (multi)
    {
        std::printf ("outputs=%d  main %.1f dB |", st.outputs, 10 * std::log10 (sum / (2.0 * total) + 1e-20));
        for (int f = 0; f < kNumSections; ++f) std::printf (" %.0f", 10 * std::log10 (auxE[f] / total + 1e-20));
        std::printf (" dB (rms per section output)\n");
    }
    std::printf ("max voices per section:");
    for (int s = 0; s < kNumSections; ++s) std::printf (" %d", maxVoices[s]);
    std::printf ("   key %d/%d   render path: %s\n", (int) snap.keyTonic, (int) snap.keyScale, e.renderPath());
    std::printf ("scenario=%s sr=%d block=%d  peak=%.3f (%.1f dBFS)  rms=%.1f dBFS  bad=%d  realtime=%.1fx  cpu=%.1f%%  snaps=%d players=%d\n",
                 scen.c_str(), sr, block, peak, 20 * std::log10 (peak + 1e-12), 10 * std::log10 (sum / (2.0 * total) + 1e-20), bad,
                 len / busy, 100.0 * busy / len, snaps, (int) snap.playersSounding);
    return bad ? 1 : 0;
}
