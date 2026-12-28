// syntkiestra: strings that nobody plays.
//
// Hardanger fiddle, nyckelharpa, sarangi and sitar carry a second set of strings under the ones that are
// played. They are never touched: the bridge shakes them, and each answers when its own note, or one that
// shares an overtone with it, sounds. This is a bank of such strings, one to every semitone of the
// instrument's middle range (as on a nyckelharpa), tuned to the current scale. They are plain string loops
// fed by the section itself, so what rings, how long it takes to build up and what is left when the bow
// stops comes out by itself.
#pragma once
#include "World.h"
#include <cstring>

namespace sk
{
class Ringing
{
public:
    static constexpr int kMax = 24;
    struct Set { int lo = 60, count = 12; float t60 = 3.0f, hf = 1.2f; };
    static Set setFor (int id, int sec)
    {
        switch (world::bodyOf (id))
        {
            case world::HARDANGER:   return { 57, 14, 3.0f, 1.5f };
            case world::NYCKELHARPA: return { 55, 14, 3.6f, 1.6f };
            case world::SARANGI:     return { 57, 24, 2.6f, 1.7f };
            case world::ESRAJ:       return { 53, 16, 2.8f, 1.4f };
            case world::SITAR:       return { 57, 18, 3.4f, 1.9f };
            case world::SAROD:       return { 55, 14, 2.8f, 1.5f };
            case world::YAYLI:       return { 43, 14, 3.4f, 1.0f };
            case world::GAMBA:       return { 38, 14, 2.4f, 0.6f };
            case world::TAGELHARPA:  return { 43, 12, 1.4f, 0.3f };
            case world::QANUN:       return { 57, 22, 2.4f, 0.9f };
            case world::KANTELE:     return { 53, 24, 5.0f, 1.6f };
            case world::HURDY:       return { 55, 14, 2.4f, 1.3f };
            case world::VIELLE:      return { 43, 12, 2.0f, 0.6f };
            case world::FIDDLE:      return { 55, 12, 1.8f, 0.6f };
            case world::AJAENG:      return { 43, 14, 2.2f, 0.5f };
            case world::GAYAGEUM:    return { 43, 24, 2.6f, 0.4f };
            case world::WIREHARP:    return { 48, 24, 5.0f, 2.0f };
            case world::HARP:        return { 45, 24, 3.6f, 0.7f };
            case world::PSALTERY:    return { 60, 20, 4.0f, 1.8f };
            case world::BRAYHARP:    return { 48, 24, 2.8f, 1.0f };
            case world::BOUZOUKI:    return { 43, 12, 2.4f, 1.0f };
            case world::ONDES:       return { 51, 12, 4.5f, 1.4f };   // the palme: twelve strings, one for every note of an octave
            case world::UPRIGHT:     return { 41, 24, 4.0f, 0.8f };
            case world::FELTPIANO:   return { 41, 24, 4.0f, 0.5f };
            case world::CIMBALOM:    return { 45, 24, 4.0f, 1.3f };
            case world::GUQIN:       return { 36, 15, 4.2f, 0.9f };
            case world::VILLAGEFIDDLE: return { 55, 12, 1.8f, 0.7f };
            case world::KONTRA:      return { 48, 12, 1.8f, 0.6f };
            case world::BASY:        return { 38, 12, 2.0f, 0.5f };
            default: break;
        }
        static const int lo[kNumSections] = { 60, 57, 50, 43, 36, 60, 50, 55, 43, 55 };
        return { lo[sec], 14, 3.0f, 1.2f };
    }
    void prepare (float rate)
    {
        sr = rate; int n = 1; while (n < (int) (sr / 48.0f) + 8) n <<= 1;
        size = n; mask = n - 1; buf.assign ((size_t) (n * kMax), 0.0f); reset();
    }
    void reset() { if (dirty) std::fill (buf.begin(), buf.end(), 0.0f); for (auto& s : st) { s.lp = 0.0f; } w = 0; amount = 0.0f; dirty = false; quiet = 1 << 30; key = -1.0f; hx = hy = 0.0f; }
    // which strings, tuned how; called when something may have changed
    template <typename PitchOf> void tune (const Set& set, float tuneKey, PitchOf&& hzOf)
    {
        const float k = (float) set.lo + 200.0f * (float) set.count + set.t60 * 0.01f + tuneKey;
        if (k == key) return;
        key = k; count = std::min (set.count, kMax);
        for (int i = 0; i < count; ++i)
        {
            auto& s = st[i];
            const float hz = clampf (hzOf (set.lo + i), 52.0f, 0.08f * sr), w0 = kTwoPi * hz / sr, wh = kTwoPi * 4000.0f / sr;
            const float t0 = set.t60 * std::pow (hz / 300.0f, -0.35f) * (0.85f + 0.3f * hashUnit ((uint32_t) (i * 37 + 5)));
            const float G0 = std::pow (10.0f, -3.0f / (t0 * hz)), Gh = std::min (G0 * 0.9995f, std::pow (10.0f, -3.0f / (std::min (set.hf, t0 * 0.9f) * hz)));
            const float r2 = (Gh / G0) * (Gh / G0), q = std::cos (w0) - r2 * std::cos (wh), e = 1.0f - r2;
            s.a = clampf (e > 1.0e-7f ? (q - std::sqrt (std::max (q * q - e * e, 0.0f))) / e : 0.0f, 0.0f, 0.95f);
            s.g = std::min (0.9999f, G0 * std::sqrt (1.0f - 2.0f * s.a * std::cos (w0) + s.a * s.a) / (1.0f - s.a));
            const float D = std::max (3.0f, sr / hz - std::atan2 (s.a * std::sin (w0), 1.0f - s.a * std::cos (w0)) / w0);
            s.d = (int) D; const float f = D - (float) s.d;
            s.c[0] = -f * (f - 1) * (f - 2) / 6.0f; s.c[1] = (f + 1) * (f - 1) * (f - 2) * 0.5f; s.c[2] = -(f + 1) * f * (f - 2) * 0.5f; s.c[3] = (f + 1) * f * (f - 1) / 6.0f;
            s.in = 0.24f * (1.0f - G0);      // a perfectly steady tone rings along 12 dB below itself; vibrato makes that less
            const float pan = 0.5f + 0.32f * ((float) i / (float) std::max (1, count - 1) - 0.5f) * ((i & 1) ? 1.0f : -1.0f) * 2.0f;
            s.l = std::cos (pan * 0.5f * kPi) * 1.414f; s.r = std::sin (pan * 0.5f * kPi) * 1.414f;
        }
    }
    bool idle() const { return quiet > (int) (0.2f * sr); }
    void process (float* L, float* R, int n, float target)
    {
        if (target <= 0.0f && amount < 1.0e-4f) { if (dirty) reset(); return; }
        dirty = true;
        const float a0 = amount; amount += (target - amount) * (1.0f - std::exp (-(float) n / (0.06f * sr)));
        const float da = (amount - a0) / (float) n;
        float pk = 0.0f;
        float xin[64], yl[64] {}, yr[64] {};
        for (int i = 0; i < n; ++i)
        {   // the bridge passes on little of the lowest frequencies
            const float x = 0.5f * (L[i] + R[i]); hy = x - hx + 0.985f * hy; hx = x; xin[i] = hy;
        }
        for (int q = 0; q < count; ++q)
        {
            auto& s = st[q]; float* b = &buf[(size_t) (q * size)];
            float lp = s.lp; int p = w; const float ga = s.g * (1.0f - s.a);
            for (int i = 0; i < n; ++i, ++p)
            {
                const float y = s.c[0] * b[(p - s.d + 1) & mask] + s.c[1] * b[(p - s.d) & mask] + s.c[2] * b[(p - s.d - 1) & mask] + s.c[3] * b[(p - s.d - 2) & mask];
                lp = ga * y + s.a * lp;
                b[p & mask] = lp + s.in * xin[i];
                yl[i] += lp * s.l; yr[i] += lp * s.r;
            }
            s.lp = std::fabs (lp) < 1.0e-15f ? 0.0f : lp;
        }
        w = (w + n) & mask;
        for (int i = 0; i < n; ++i)
        {
            const float g = a0 + da * (float) (i + 1);
            pk = std::max (pk, std::fabs (yl[i]));
            L[i] += yl[i] * g; R[i] += yr[i] * g;
        }
        quiet = pk < 2.0e-6f ? quiet + n : 0;
        if (! std::isfinite (pk) || pk > 1.0e3f) { dirty = true; reset(); }
    }

private:
    struct Str { int d = 100; float c[4] {}, a = 0, g = 0, lp = 0, in = 0, l = 1, r = 1; };
    Str st[kMax]; std::vector<float> buf;
    float sr = 48000.0f, amount = 0.0f, key = -1.0f, hx = 0.0f, hy = 0.0f; int size = 0, mask = 0, w = 0, count = 0, quiet = 1 << 30; bool dirty = false;
};
} // namespace sk
