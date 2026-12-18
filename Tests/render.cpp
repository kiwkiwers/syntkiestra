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
    if (std::getenv ("NOLIM")) st.safeLimiter = false;
    std::vector<Ev> ev;
    double len = 14.0;
    auto chord = [&] (double t0, double t1, std::initializer_list<int> notes, int vel = 96, int chan = 0)
    {
        for (int n : notes) { ev.push_back ({ t0, (uint8_t) (0x90 | chan), (uint8_t) n, (uint8_t) vel }); ev.push_back ({ t1, (uint8_t) (0x80 | chan), (uint8_t) n, 64 }); }
    };
    auto setP = [&] (const char* id, float v) { e.setParam (paramIndex (id), v); };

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
    else if (scen == "legato")
    {
        setP ("legato", 1); setP ("glide", 0.5f);
        int line[] = { 60, 62, 64, 65, 67, 65, 64, 62, 60 };
        for (int i = 0; i < 9; ++i) chord (0.2 + i * 0.5, 0.2 + (i + 1) * 0.5 + 0.02, { line[i] });
        chord (0.2, 4.9, { 48 });
        len = 7.0;
    }
    e.pushSettings (st);
    Routes rt; rt.n = 1; rt.r[0] = { SRC_LFO1, paramIndex ("color"), 0.2f };
    e.pushRoutes (rt);

    std::sort (ev.begin(), ev.end(), [] (const Ev& a, const Ev& b) { return a.t < b.t; });
    const int total = (int) (len * sr);
    std::vector<float> L ((size_t) total), R ((size_t) total);
    std::vector<MidiEvent> blockEv;
    size_t ei = 0;
    double busy = 0.0;
    float peak = 0.0f; double sum = 0.0; int bad = 0;
    Snapshot snap; int snaps = 0;
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = std::min (block, total - pos);
        blockEv.clear();
        while (ei < ev.size() && ev[ei].t * sr < pos + n)
        {
            MidiEvent m; m.pos = std::max (0, (int) (ev[ei].t * sr) - pos); m.status = ev[ei].s; m.d1 = ev[ei].a; m.d2 = ev[ei].b;
            blockEv.push_back (m); ++ei;
        }
        e.setTransport (120.0, pos / (double) sr * 2.0, true);
        const auto t0 = std::chrono::steady_clock::now();
        e.process (L.data() + pos, R.data() + pos, n, blockEv.data(), (int) blockEv.size());
        busy += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        for (int i = 0; i < n; ++i)
        {
            const float a = L[(size_t) (pos + i)], b = R[(size_t) (pos + i)];
            if (! std::isfinite (a) || ! std::isfinite (b)) ++bad;
            peak = std::fmax (peak, std::fmax (std::fabs (a), std::fabs (b)));
            sum += a * a + b * b;
        }
        if (e.readSnapshot (snap)) ++snaps;
    }
    writeWav (out, L, R, sr);
    std::printf ("scenario=%s sr=%d block=%d  peak=%.3f (%.1f dBFS)  rms=%.1f dBFS  bad=%d  realtime=%.1fx  cpu=%.1f%%  snaps=%d players=%d\n",
                 scen.c_str(), sr, block, peak, 20 * std::log10 (peak + 1e-12), 10 * std::log10 (sum / (2.0 * total) + 1e-20), bad,
                 len / busy, 100.0 * busy / len, snaps, (int) snap.playersSounding);
    return bad ? 1 : 0;
}
