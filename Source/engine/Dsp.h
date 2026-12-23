// syntkiestra: small DSP building blocks. All real-time safe: no allocation after prepare().
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#if defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64)
 #include <emmintrin.h>
 #define SK_SIMD_SSE 1
#else
 #define SK_SIMD_SSE 0
#endif

namespace sk
{
constexpr float kPi = 3.14159265358979f;
constexpr float kTwoPi = 6.28318530717959f;

inline float clampf (float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
inline float clamp01 (float x) { return clampf (x, 0.0f, 1.0f); }
inline float lerpf (float a, float b, float t) { return a + (b - a) * t; }
inline float dbToGain (float db) { return std::exp (db * 0.115129255f); }
inline float gainToDb (float g) { return 20.0f * std::log10 (std::max (g, 1.0e-9f)); }
inline float midiToHz (float m, float a4) { return a4 * std::exp2 ((m - 69.0f) / 12.0f); }
inline float smoothstep (float x) { x = clamp01 (x); return x * x * (3.0f - 2.0f * x); }

// Fast exp2 / log2 for control-rate maths (relative error below 2e-7 and 1e-4 respectively).
inline float fastExp2 (float x)
{
    x = clampf (x, -126.0f, 126.0f);
    const float xi = std::floor (x), f = x - xi;
    const float p = 1.0f + f * (0.693147182f + f * (0.240226507f + f * (0.0555041087f + f * (0.00961812911f + f * 0.00133335581f))));
    const uint32_t bits = (uint32_t) ((int) xi + 127) << 23;
    float sc; std::memcpy (&sc, &bits, 4);
    return p * sc;
}
inline float fastLog2 (float x)
{
    uint32_t bits; std::memcpy (&bits, &x, 4);
    const float e = (float) ((int) ((bits >> 23) & 255) - 127);
    bits = (bits & 0x007FFFFFu) | 0x3F800000u;
    float m; std::memcpy (&m, &bits, 4);   // 1 <= m < 2
    const float t = (m - 1.0f) / (m + 1.0f), t2 = t * t;
    return e + t * (2.885390082f + t2 * (0.961796694f + t2 * (0.577078016f + t2 * 0.412198583f)));
}
inline float fastExp (float x) { return fastExp2 (x * 1.442695041f); }
// sin (2 pi x) for any x, max error about 1e-4: for slow modulation, not for audio oscillators
inline float fastSinCycles (float x)
{
    float t = x - std::floor (x);            // 0..1
    t = t < 0.5f ? t : t - 1.0f;             // -0.5..0.5
    const float y = 8.0f * t - 16.0f * t * std::fabs (t);
    return 0.225f * (y * std::fabs (y) - y) + y;
}
inline float fastPow (float b, float e) { return b <= 0.0f ? 0.0f : fastExp2 (e * fastLog2 (b)); }
inline float fastDbToGain (float db) { return fastExp2 (db * 0.1660964047f); }
inline float fastMidiToHz (float m, float a4) { return a4 * fastExp2 ((m - 69.0f) * (1.0f / 12.0f)); }

// The same, four at a time where the processor can: whole spectra are worked out this way
#if SK_SIMD_SSE
inline __m128 exp2x4 (__m128 x)
{
    x = _mm_min_ps (_mm_max_ps (x, _mm_set1_ps (-126.0f)), _mm_set1_ps (126.0f));
    __m128i i = _mm_cvttps_epi32 (x); __m128 xi = _mm_cvtepi32_ps (i);
    const __m128 below = _mm_cmpgt_ps (xi, x); xi = _mm_sub_ps (xi, _mm_and_ps (below, _mm_set1_ps (1.0f))); i = _mm_add_epi32 (i, _mm_castps_si128 (below));   // floor
    const __m128 f = _mm_sub_ps (x, xi);
    __m128 p = _mm_add_ps (_mm_set1_ps (0.00961812911f), _mm_mul_ps (f, _mm_set1_ps (0.00133335581f)));
    p = _mm_add_ps (_mm_set1_ps (0.0555041087f), _mm_mul_ps (f, p)); p = _mm_add_ps (_mm_set1_ps (0.240226507f), _mm_mul_ps (f, p));
    p = _mm_add_ps (_mm_set1_ps (0.693147182f), _mm_mul_ps (f, p)); p = _mm_add_ps (_mm_set1_ps (1.0f), _mm_mul_ps (f, p));
    return _mm_mul_ps (p, _mm_castsi128_ps (_mm_slli_epi32 (_mm_add_epi32 (i, _mm_set1_epi32 (127)), 23)));
}
inline __m128 log2x4 (__m128 x)
{
    const __m128i b = _mm_castps_si128 (x); const __m128 e = _mm_cvtepi32_ps (_mm_sub_epi32 (_mm_and_si128 (_mm_srli_epi32 (b, 23), _mm_set1_epi32 (255)), _mm_set1_epi32 (127)));
    const __m128 m = _mm_castsi128_ps (_mm_or_si128 (_mm_and_si128 (b, _mm_set1_epi32 (0x007FFFFF)), _mm_set1_epi32 (0x3F800000))), one = _mm_set1_ps (1.0f);
    const __m128 t = _mm_div_ps (_mm_sub_ps (m, one), _mm_add_ps (m, one)), t2 = _mm_mul_ps (t, t);
    __m128 p = _mm_add_ps (_mm_set1_ps (0.577078016f), _mm_mul_ps (t2, _mm_set1_ps (0.412198583f))); p = _mm_add_ps (_mm_set1_ps (0.961796694f), _mm_mul_ps (t2, p)); p = _mm_add_ps (_mm_set1_ps (2.885390082f), _mm_mul_ps (t2, p));
    return _mm_add_ps (e, _mm_mul_ps (t, p));
}
#endif
// a[i] = 10^(db[i]/20). Both sixteen-byte aligned; writes up to three past n
inline void dbToGains (const float* db, float* a, int n)
{
#if SK_SIMD_SSE
    const __m128 c = _mm_set1_ps (0.1660964047f); for (int i = 0; i < n; i += 4) _mm_store_ps (a + i, exp2x4 (_mm_mul_ps (c, _mm_load_ps (db + i))));
#else
    for (int i = 0; i < n; ++i) a[i] = fastDbToGain (db[i]);
#endif
}

// ---------------------------------------------------------------- random
inline uint32_t hash32 (uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
    return x;
}
inline float hashUnit (uint32_t x) { return (hash32 (x) >> 8) * (1.0f / 16777216.0f); }

// xoshiro128+ : fast, good statistical quality for audio noise
struct Rng
{
    uint32_t s[4] { 0x9E3779B9u, 0x243F6A88u, 0xB7E15162u, 0x1BADB002u };
    void seed (uint32_t v)
    {
        for (int i = 0; i < 4; ++i) { v += 0x9E3779B9u; s[i] = hash32 (v) | 1u; }
    }
    static uint32_t rotl (uint32_t x, int k) { return (x << k) | (x >> (32 - k)); }
    uint32_t next()
    {
        const uint32_t result = s[0] + s[3];
        const uint32_t t = s[1] << 9;
        s[2] ^= s[0]; s[3] ^= s[1]; s[1] ^= s[2]; s[0] ^= s[3];
        s[2] ^= t; s[3] = rotl (s[3], 11);
        return result;
    }
    float unit() { return (next() >> 8) * (1.0f / 16777216.0f); }
    float bipolar() { return unit() * 2.0f - 1.0f; }
};

// Smooth value noise in -1..1 (cubic Hermite between random points), used for drift and "drift" LFOs.
struct SmoothNoise
{
    float p0 = 0, p1 = 0, p2 = 0, p3 = 0, t = 0;
    uint32_t state = 1;
    void seed (uint32_t s) { state = s | 1u; p0 = draw(); p1 = draw(); p2 = draw(); p3 = draw(); t = 0; }
    float draw() { state = hash32 (state + 0x632BE5ABu); return (state >> 8) * (2.0f / 16777216.0f) - 1.0f; }
    // advance by dt (in cycles of the noise rate) and return the current value
    float tick (float dt)
    {
        t += dt;
        while (t >= 1.0f) { t -= 1.0f; p0 = p1; p1 = p2; p2 = p3; p3 = draw(); }
        const float c0 = p1, c1 = 0.5f * (p2 - p0), c2 = p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3, c3 = 0.5f * (p3 - p0) + 1.5f * (p1 - p2);
        return clampf (((c3 * t + c2) * t + c1) * t + c0, -1.0f, 1.0f);
    }
};

// ---------------------------------------------------------------- filters
struct OnePoleLP
{
    float a = 1.0f, z = 0.0f;
    void setCutoff (float hz, float sr) { a = 1.0f - std::exp (-kTwoPi * clampf (hz, 1.0f, 0.49f * sr) / sr); }
    float process (float x) { z += a * (x - z); return z; }
    void reset (float v = 0) { z = v; }
};

struct DCBlock
{
    float x1 = 0, y1 = 0, r = 0.9995f;
    void setup (float sr) { r = 1.0f - 2.0f * kPi * 10.0f / sr; }
    float process (float x) { float y = x - x1 + r * y1; x1 = x; y1 = y; return y; }
};

// Zero-delay-feedback state variable filter (Zavalishin / Simper "linear trapezoidal").
// Stable under fast modulation. Outputs low, band, high; bell() gives a peaking EQ.
struct SVF
{
    float g = 0, k = 1, a1 = 0, a2 = 0, a3 = 0;
    float ic1 = 0, ic2 = 0;
    float lp = 0, bp = 0, hp = 0;
    void set (float hz, float q, float sr)
    {
        g = std::tan (kPi * clampf (hz, 10.0f, 0.48f * sr) / sr);
        k = 1.0f / std::max (q, 0.05f);
        a1 = 1.0f / (1.0f + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    inline void tick (float x)
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1; ic2 = 2.0f * v2 - ic2;
        lp = v2; bp = v1; hp = x - k * v1 - v2;
    }
    float bandNorm() const { return k * bp; }   // unity peak gain band-pass
    void reset() { ic1 = ic2 = lp = bp = hp = 0; }
};

// Peaking (bell) EQ built on the SVF: out = x + (A^2 - 1) * k * bp, with k = 1 / (Q * A)
struct Bell
{
    SVF f; float m = 0;
    void set (float hz, float q, float gainDb, float sr)
    {
        const float A = std::pow (10.0f, gainDb / 40.0f);
        f.set (hz, q * A, sr);
        m = (A * A - 1.0f);
    }
    float process (float x) { f.tick (x); return x + m * f.bandNorm(); }
    void reset() { f.reset(); }
};

// ---------------------------------------------------------------- nonlinearity
// First-order antiderivative anti-aliasing for tanh (Parker, Zavalishin, Le Bivic 2016)
struct AdaaTanh
{
    float x1 = 0, F1 = 0;
    static float logcosh (float x) { const float a = std::fabs (x); return a + std::log1p (std::exp (-2.0f * a)) - 0.69314718f; }
    float process (float x)
    {
        const float F = logcosh (x);
        const float d = x - x1;
        float y = std::fabs (d) > 1.0e-4f ? (F - F1) / d : std::tanh (0.5f * (x + x1));
        x1 = x; F1 = F;
        return y;
    }
    void reset() { x1 = 0; F1 = 0; }
};

// ---------------------------------------------------------------- delays
struct DelayBuf
{
    std::vector<float> buf; int mask = 0, w = 0;
    void prepare (int minSize)
    {
        int n = 1; while (n < minSize) n <<= 1;
        buf.assign ((size_t) n, 0.0f); mask = n - 1; w = 0;
    }
    inline void push (float x) { buf[(size_t) w] = x; w = (w + 1) & mask; }
    inline float read (int delay) const { return buf[(size_t) ((w - 1 - delay) & mask)]; }
    inline float readFrac (float delay) const
    {
        const int i = (int) delay; const float f = delay - (float) i;
        return read (i) + f * (read (i + 1) - read (i));
    }
    void clear() { std::fill (buf.begin(), buf.end(), 0.0f); }
};

// ---------------------------------------------------------------- thread hand-off
// Classic lock-free triple buffer. Single writer (message thread), single reader (audio thread).
// Neither side ever blocks; the reader always gets the most recent complete value.
template <typename T>
struct TripleBuffer
{
    T buf[3] {};
    std::atomic<uint8_t> middle { 1 };   // slot index, bit 2 set when it holds unread data
    uint8_t back = 0, front = 2;
    void write (const T& v)
    {
        buf[back] = v;
        back = (uint8_t) (middle.exchange ((uint8_t) (back | 4u), std::memory_order_acq_rel) & 3u);
    }
    bool read (T& out)
    {
        if ((middle.load (std::memory_order_acquire) & 4u) == 0) return false;
        front = (uint8_t) (middle.exchange (front, std::memory_order_acq_rel) & 3u);
        out = buf[front];
        return true;
    }
    // the same without copying: what it points at stays as it is until the next call
    const T* flip()
    {
        if ((middle.load (std::memory_order_acquire) & 4u) == 0) return nullptr;
        front = (uint8_t) (middle.exchange (front, std::memory_order_acq_rel) & 3u);
        return &buf[front];
    }
};

// Seqlock for engine -> UI snapshots. Audio thread writes, message thread reads.
template <typename T>
struct SeqLock
{
    std::atomic<uint32_t> seq { 0 };
    T data {};
    void write (const T& v)
    {
        seq.fetch_add (1, std::memory_order_acq_rel);
        std::atomic_thread_fence (std::memory_order_release);
        std::memcpy (&data, &v, sizeof (T));
        std::atomic_thread_fence (std::memory_order_release);
        seq.fetch_add (1, std::memory_order_acq_rel);
    }
    bool read (T& out) const
    {
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            const uint32_t s0 = seq.load (std::memory_order_acquire);
            if (s0 & 1u) continue;
            std::atomic_thread_fence (std::memory_order_acquire);
            std::memcpy (&out, &data, sizeof (T));
            std::atomic_thread_fence (std::memory_order_acquire);
            if (seq.load (std::memory_order_acquire) == s0) return true;
        }
        return false;
    }
};
} // namespace sk
