// syntkiestra: plucked strings, as a physical model (digital waveguide).
//
// One string is two loops, for its two directions of vibration: the one that drives the body fades
// fast, the other slowly and a hair out of tune, which gives the quick bloom and long, slightly
// moving tail of a real pluck. Each loop has
//  - a delay line for the travelling wave, read with third-order interpolation so bends stay smooth;
//  - a loss filter fitted to two measured decay times, one at the fundamental and one at 4 kHz;
//  - four allpass filters that stretch the upper partials the way a stiff string does.
// The nail lifts the string and lets go: the force on the bridge is then a pulse as wide as the
// distance from the plucking point to the bridge, which is what is written into the loops, together
// with a short scrape of the nail. The body is on the section bus (modes below).
#pragma once
#include "World.h"
#include <cstring>

namespace sk::pluck
{
struct Def
{
    float t60, t60Pitch;     // decay at 220 Hz in seconds, and how much shorter it gets per octave up
    float t60Hf;             // decay near 4 kHz
    float stiff;             // inharmonicity at 220 Hz
    float beta;              // plucking point, as a part of the string
    float softMs, hardMs;    // how round the pluck is, pp and ff
    float nail;              // scrape of the nail
    float bloom;             // how much faster the first direction fades
    float second;            // level of the slow one
    float moveCents;         // detuning between the two
    float level;             // dB
    float ring;              // how long it keeps ringing after the key is released (1: until it fades)
    float rollHz;            // speed of the roll
};
inline const Def& def (int id)
{
    static const Def d[4] = {
        // pipa: wood, frets, plucked with nails close to the bridge
        { 3.0f, 0.55f, 0.50f, 1.3e-4f, 0.11f, 0.30f, 0.055f, 0.60f, 3.2f, 0.30f, 0.9f, 0.0f, 0.12f, 12.5f },
        // guzheng: long steel strings over a big box, measured 5 s at 150 Hz, 1 s at 2 kHz
        { 5.2f, 0.62f, 0.75f, 9.0e-5f, 0.145f, 0.32f, 0.06f, 0.46f, 4.4f, 0.38f, 0.7f, -1.0f, 0.85f, 11.0f },
        // ruan: round body, softer plectrum, warm
        { 3.4f, 0.5f, 0.34f, 8.0e-5f, 0.17f, 0.60f, 0.16f, 0.28f, 2.6f, 0.32f, 0.8f, 0.0f, 0.2f, 11.5f },
        // yatga: gut and nylon as well as steel, played with the fingertips as well as nails
        { 4.2f, 0.6f, 0.44f, 7.0e-5f, 0.17f, 0.55f, 0.13f, 0.26f, 2.8f, 0.34f, 0.8f, -1.0f, 0.75f, 9.5f } };
    return d[id == world::PIPA ? 0 : id == world::GUZHENG ? 1 : id == world::RUAN ? 2 : 3];
}
// Bodies, for the section bus
inline const Mode* body (int id)
{
    static const Mode pipa[kBodyModes] = { { 170, -5, 1.5f }, { 440, 5, 5 }, { 590, 4, 7 }, { 660, 5, 7 }, { 880, 6, 6 }, { 1250, -6, 3 }, { 1700, 2, 5 }, { 2400, -2, 3 }, { 3400, 3, 2.5f }, { 8000, 3, 0.7f } };
    static const Mode zheng[kBodyModes] = { { 95, -7, 1.3f }, { 185, 3, 4 }, { 300, 2, 6 }, { 440, 3, 6 }, { 620, 1, 5 }, { 800, 2, 6 }, { 1500, -6, 1.0f }, { 2500, 2, 1.6f }, { 5200, 3, 1.0f }, { 9500, 8, 0.7f } };
    static const Mode ruan[kBodyModes] = { { 110, 3, 4 }, { 205, 6, 5 }, { 330, 4, 6 }, { 520, 3, 6 }, { 760, -1, 5 }, { 1150, 0, 4 }, { 1800, -5, 2 }, { 2700, -4, 2 }, { 4200, -5, 1.2f }, { 8000, -4, 0.7f } };
    static const Mode yat[kBodyModes] = { { 90, -5, 1.4f }, { 170, 4, 4 }, { 270, 4, 6 }, { 410, 4, 6 }, { 640, 2, 5 }, { 860, 1, 6 }, { 1500, -8, 1.0f }, { 2600, -6, 1.5f }, { 5000, -1, 1.0f }, { 9000, 3, 0.7f } };
    return id == world::PIPA ? pipa : id == world::GUZHENG ? zheng : id == world::RUAN ? ruan : yat;
}

constexpr int kStages = 4;

struct Loop
{
    std::vector<float> buf; int mask = 0, w = 0;
    float g = 0.0f, a = 0.0f, lp = 0.0f, c = 0.0f, apx[kStages] {}, apy[kStages] {};
    float D = 100.0f, dD = 0.0f, fixed = 0.0f;   // delay length, its change per sample, delay of the filters
    void prepare (int size) { int n = 1; while (n < size) n <<= 1; buf.assign ((size_t) n, 0.0f); mask = n - 1; w = 0; }
    void clear() { std::fill (buf.begin(), buf.end(), 0.0f); lp = 0.0f; for (int i = 0; i < kStages; ++i) apx[i] = apy[i] = 0.0f; }

    static float apDelay (float c, float w0) { return 1.0f - 2.0f / w0 * std::atan2 (c * std::sin (w0), 1.0f + c * std::cos (w0)); }
    static float lpDelay (float a, float w0) { return std::atan2 (a * std::sin (w0), 1.0f - a * std::cos (w0)) / w0; }

    // decay times at the fundamental and at fh, stiffness B
    void design (float f0, float t0, float th, float fh, float B, float sr)
    {
        const float w0 = kTwoPi * f0 / sr;
        fh = std::min (std::max (fh, 3.0f * f0), 0.4f * sr);
        const float wh = kTwoPi * fh / sr;
        const float G0 = std::pow (10.0f, -3.0f / (std::max (t0, 0.02f) * f0));
        const float Gh = std::min (G0 * 0.9995f, std::pow (10.0f, -3.0f / (std::max (std::min (th, t0 * 0.95f), 0.01f) * f0)));
        const float r2 = (Gh / G0) * (Gh / G0), c0 = std::cos (w0), ch = std::cos (wh);
        const float q = c0 - r2 * ch, e = 1.0f - r2;
        a = clampf (e > 1.0e-7f ? (q - std::sqrt (std::max (q * q - e * e, 0.0f))) / e : 0.0f, 0.0f, 0.97f);
        g = std::min (0.99995f, G0 * std::sqrt (1.0f - 2.0f * a * c0 + a * a) / (1.0f - a));
        // stiffness: the K-th partial has to come out sharp by sqrt (1 + B K^2)
        const float N = sr / f0;
        const int K = std::max (4, std::min (18, (int) (0.3f * N)));
        const float wk = std::min (3.0f, w0 * (float) K * std::sqrt ((1.0f + B * (float) (K * K)) / (1.0f + B)));
        const float want = N * (1.0f - std::sqrt ((1.0f + B) / (1.0f + B * (float) (K * K)))) - (lpDelay (a, w0) - lpDelay (a, wk));
        c = 0.0f;
        if (want > 0.0f)
        {
            float lo = -0.93f, hi = 0.0f;
            for (int i = 0; i < 18; ++i)
            {
                const float m = 0.5f * (lo + hi);
                const float got = kStages * (apDelay (m, w0) - apDelay (m, wk));
                if (got > want || kStages * apDelay (m, w0) + lpDelay (a, w0) > N - 6.0f) lo = m; else hi = m;
            }
            c = hi;
        }
        if (kStages * apDelay (c, w0) + lpDelay (a, w0) > N - 4.0f) c = 0.0f;
        fixed = lpDelay (a, w0) + kStages * apDelay (c, w0);
    }
    inline float tick (float x, float loss)
    {
        const float d = std::max (2.0f, D);
        const int i = (int) d; const float f = d - (float) i;
        // third-order Lagrange around the read point
        const float ym1 = buf[(size_t) ((w - i + 1) & mask)], y0 = buf[(size_t) ((w - i) & mask)], y1 = buf[(size_t) ((w - i - 1) & mask)], y2 = buf[(size_t) ((w - i - 2) & mask)];
        const float c0 = y0, c1 = y1 - ym1 * (1.0f / 3.0f) - y0 * 0.5f - y2 * (1.0f / 6.0f), c2 = 0.5f * (ym1 + y1) - y0, c3 = (y2 - ym1) * (1.0f / 6.0f) + 0.5f * (y0 - y1);
        float y = ((c3 * f + c2) * f + c1) * f + c0;
        lp = g * (1.0f - a) * y + a * lp; y = lp;
        for (int s = 0; s < kStages; ++s) { const float o = c * (y - apy[s]) + apx[s]; apx[s] = y; apy[s] = o; y = o; }
        y *= loss;
        buf[(size_t) (w & mask)] = y + x;
        w = (w + 1) & mask;
        D += dD;
        return y + x;
    }
};

struct String
{
    Loop v, h;
    bool active = false;
    float sr = 48000.0f, f0 = 0.0f;
    int excN = 0, excPos = 1 << 30, excW = 0; float excEdge = 8.0f, excAmp = 0.0f, excMean = 0.0f;
    float relight = 1.0f; int relightN = 0;             // what is left of the old vibration when the nail lands on it
    float nailAmp = 0.0f, nailDecay = 0.0f; SVF nailF; Rng rng;
    float knock = 0.0f, knockDecay = 0.0f; OnePoleLP knockLp;
    float loss = 1.0f, second = 0.3f, detune = 1.0f;
    float gL = 0.0f, gR = 0.0f;                         // output gain at the end of the last block
    float peak = 0.0f; int quiet = 0;
    float hpX = 0.0f, hpY = 0.0f;

    void prepare (float rate, uint32_t seed) { sr = rate; v.prepare ((int) (rate / 24.0f) + 8); h.prepare ((int) (rate / 24.0f) + 8); rng.seed (seed); reset(); }
    void reset() { if (active || peak > 0.0f) { v.clear(); h.clear(); } active = false; excPos = 1 << 30; nailAmp = knock = 0.0f; gL = gR = peak = hpX = hpY = 0.0f; relightN = 0; f0 = 0.0f; nailF.reset(); knockLp.reset(); quiet = 0; }

    void setPitch (float hz, int n)
    {   // glide the delay lines to the new length over the block
        hz = clampf (hz, 26.0f, 0.08f * sr);
        const float Dv = std::max (2.0f, sr / hz - v.fixed), Dh = std::max (2.0f, sr / (hz * detune) - h.fixed);
        v.dD = (Dv - v.D) / (float) n; h.dD = (Dh - h.D) / (float) n;
        f0 = hz;
    }
    void strike (const Def& d, float hz, float vel, float amp, float point, float muted)
    {
        hz = clampf (hz, 26.0f, 0.08f * sr);
        const bool sameNote = active && f0 > 0.0f && std::fabs (hz / f0 - 1.0f) < 0.02f;
        const float oct = std::log2 (hz / 220.0f);
        float t0 = d.t60 * std::exp2 (-d.t60Pitch * oct); t0 = clampf (t0, 0.25f, 12.0f);
        float th = d.t60Hf * (hz > 1000.0f ? 0.8f : 1.0f);
        if (muted > 0.0f) { t0 = lerpf (t0, 0.16f, muted); th = lerpf (th, 0.05f, muted); }
        const float B = d.stiff * std::exp2 (0.9f * oct);   // short strings are stiffer
        detune = std::exp2 (d.moveCents * (0.6f + 0.8f * rng.unit()) / 1200.0f);
        v.design (hz, t0 / d.bloom, th * 0.75f, 4000.0f, B, sr);
        h.design (hz * detune, t0, th * 1.25f, 4000.0f, B, sr);
        second = d.second;
        if (! active) { v.clear(); h.clear(); }
        v.D = std::max (2.0f, sr / hz - v.fixed); h.D = std::max (2.0f, sr / (hz * detune) - h.fixed); v.dD = h.dD = 0.0f;
        relight = sameNote ? 0.3f : 0.06f; relightN = (int) (sr / hz) + 1;
        // the pulse: as wide as the plucked part of the string, its edges rounded by the finger or nail
        const float N = sr / hz, beta = clampf (d.beta * (0.92f + 0.16f * rng.unit()) + (point - 0.5f) * -0.16f, 0.03f, 0.48f);
        excN = (int) N; excW = std::max (2, (int) (beta * N));
        const float ms = d.softMs * std::pow (d.hardMs / d.softMs, clamp01 (vel));
        excEdge = std::max (1.5f, ms * 0.001f * sr);
        excAmp = amp * 0.707f / std::sqrt (std::max (beta * (1.0f - beta), 0.02f)); excMean = (float) excW / (float) std::max (1, excN);
        excPos = 0;
        nailAmp = amp * d.nail * (0.15f + 0.85f * vel * vel); nailDecay = std::exp (-1.0f / ((0.0014f + 0.0012f * rng.unit()) * sr));
        nailF.set (3600.0f + 1500.0f * vel, 0.8f, sr);
        knock = amp * 0.5f * (0.3f + 0.7f * vel); knockDecay = std::exp (-1.0f / (0.007f * sr)); knockLp.setCutoff (320.0f, sr);
        loss = 1.0f; active = true; quiet = 0; f0 = hz;
    }
    // the key is up: the hand (or the lack of one) stops the string within about ms
    void damp (float ms) { loss = std::pow (10.0f, -3.0f / std::max (1.0f, ms * 0.001f * std::max (f0, 30.0f))); }

    void process (float* L, float* R, int n, float gl, float gr)
    {
        const float inv = 1.0f / (float) n, dl = (gl - gL) * inv, dr = (gr - gR) * inv;
        float pk = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            float x = 0.0f;
            if (excPos < excN + (int) excEdge)
            {
                const float t = (float) excPos;
                const float up = smoothstep (t / excEdge), down = 1.0f - smoothstep ((t - (float) excW) / excEdge);
                x = excAmp * (std::min (up, down) - (excPos < excN ? excMean : 0.0f));
                ++excPos;
            }
            float keep = loss;
            if (relightN > 0) { keep *= relight; --relightN; }
            float extra = 0.0f;
            if (nailAmp > 1.0e-6f) { nailF.tick (rng.bipolar() * nailAmp); extra = nailF.bandNorm(); nailAmp *= nailDecay; }
            if (knock > 1.0e-6f) { extra += 2.0f * knockLp.process (rng.bipolar() * knock); knock *= knockDecay; }
            const float a = v.tick (x + 0.25f * extra, keep), b = h.tick (x * 0.8f, keep);
            float y = a * (1.0f - 0.35f * second) + b * second + extra;
            const float hp = y - hpX + 0.9985f * hpY; hpX = y; hpY = hp; y = hp;
            pk = std::max (pk, std::fabs (y));
            gL += dl; gR += dr;
            L[i] += y * gL; R[i] += y * gR;
        }
        gL = gl; gR = gr;
        peak = pk;
        if (! std::isfinite (pk) || pk > 1.0e3f) { peak = 1.0f; reset(); return; }
        quiet = pk < 2.0e-5f && excPos >= excN ? quiet + n : 0;
        if (quiet > (int) (0.05f * sr)) { peak = 1.0f; reset(); }
    }
};
} // namespace sk::pluck
