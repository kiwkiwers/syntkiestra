#include "Learn.h"
#include <algorithm>
#include <cmath>
#include <array>
#include <complex>
#include <cstring>
#include <functional>
#include <numeric>

namespace sk::learn
{
namespace
{
using cf = std::complex<float>;
constexpr double kSr = 48000.0;
constexpr float kPiF = 3.14159265358979f;

float dbOf (double p) { return (float) (10.0 * std::log10 (std::max (p, 1.0e-20))); }
float median (std::vector<float> v) { if (v.empty()) return 0.0f; const size_t m = v.size() / 2; std::nth_element (v.begin(), v.begin() + (long) m, v.end()); return v[m]; }
float percentile (std::vector<float> v, float q) { if (v.empty()) return 0.0f; const size_t m = std::min (v.size() - 1, (size_t) (q * (float) v.size())); std::nth_element (v.begin(), v.begin() + (long) m, v.end()); return v[m]; }

void fft (std::vector<cf>& a, bool inverse = false)
{
    const size_t n = a.size();
    static thread_local std::vector<cf> w; if (w.size() < n / 2 || w.empty()) { w.resize (std::max<size_t> (n / 2, 1)); }
    static thread_local size_t made = 0; if (made != w.size()) { made = w.size(); for (size_t k = 0; k < made; ++k) { const double g = -3.14159265358979323846 * (double) k / (double) made; w[k] = cf ((float) std::cos (g), (float) std::sin (g)); } }
    for (size_t i = 1, j = 0; i < n; ++i) { size_t bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) std::swap (a[i], a[j]); }
    const float sg = inverse ? -1.0f : 1.0f; float* x = reinterpret_cast<float*> (a.data());
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const size_t h = len / 2, step = 2 * made / len;
        for (size_t i = 0; i < n; i += len)
            for (size_t k = 0; k < h; ++k)
            {
                const cf q = w[k * step]; const float wr = q.real(), wi = sg * q.imag(); float *u = x + 2 * (i + k), *v = u + len;
                const float vr = v[0] * wr - v[1] * wi, vi = v[0] * wi + v[1] * wr; v[0] = u[0] - vr; v[1] = u[1] - vi; u[0] += vr; u[1] += vi;
            }
    }
    if (inverse) for (auto& y : a) y /= (float) n;
}

// a windowed sinc, read at any point
struct Sinc
{
    static constexpr int kHalf = 12, kPhases = 256;
    float t[kPhases + 1][2 * kHalf];
    explicit Sinc (float cutoff)
    {
        for (int p = 0; p <= kPhases; ++p)
            for (int i = 0; i < 2 * kHalf; ++i)
            {
                const float d = (float) (i - kHalf + 1) - (float) p / kPhases, x = kPiF * d * cutoff;
                const float w = std::fabs (d) >= kHalf ? 0.0f : 0.5f + 0.5f * std::cos (kPiF * d / kHalf);
                t[p][i] = w * (std::fabs (x) < 1.0e-5f ? 1.0f : std::sin (x) / x) * cutoff;
            }
    }
    float at (const float* x, long n, double pos) const
    {
        const long i = (long) std::floor (pos); const int p = (int) ((pos - (double) i) * kPhases + 0.5);
        if (i - kHalf + 1 < 0 || i + kHalf >= n) return 0.0f;
        const float* s = x + i - kHalf + 1; float y = 0.0f;
        for (int k = 0; k < 2 * kHalf; ++k) y += s[k] * t[p][k];
        return y;
    }
};

struct Note
{
    std::vector<float> x;          // 48 kHz, from a little before its start
    int on = 0;                    // where it starts, in samples
    float f0 = 0.0f;               // the middle of it
    std::vector<float> f;          // f0 every 5 ms
    std::vector<float> env;        // level every 5 ms, dB
    float floorDb = -90.0f;
    bool plucked = false; float slope = 0.0f, attackMs = 0.0f;
    int s0 = 0, s1 = 0;            // the steady part, in 5 ms steps
    // per harmonic
    int K = 0; std::vector<float> h, nz;   // power of each harmonic, and noise power around it, over the steady part
    std::vector<std::vector<float>> ht;    // the same through time (dB), every step of 'hop' seconds
    float hop = 0.02f;
    int hint = -1; float dyn = 0.55f, power = -100.0f;   // how loudly it was played: what we were told, what we made of it; its level, dB
};
constexpr int kStep = 240;   // 5 ms

std::vector<float> envelope (const std::vector<float>& x)
{
    const int n = (int) x.size() / kStep; std::vector<double> c (x.size() + 1, 0.0);
    for (size_t i = 0; i < x.size(); ++i) c[i + 1] = c[i] + (double) x[i] * x[i];
    std::vector<float> e ((size_t) std::max (n, 0));
    for (int i = 0; i < n; ++i) { const size_t a = (size_t) std::max (0, i * kStep - kStep), b = std::min (x.size(), (size_t) (i * kStep + 2 * kStep)); e[(size_t) i] = dbOf ((c[b] - c[a]) / (double) std::max<size_t> (1, b - a)); }
    return e;
}

// cut a recording into its notes: at silences, and where the level jumps up again
void segment (std::vector<float> x, int hint, std::vector<Note>& out)
{
    // a gentle high-pass: rumble would hide the silences
    { float px = 0, py = 0; for (auto& v : x) { const float y = v - px + 0.9965f * py; px = v; py = y; v = y; } }
    const auto e = envelope (x); if (e.size() < 20) return;
    const float top = *std::max_element (e.begin(), e.end()), flo = percentile (e, 0.03f);
    if (top < -70.0f) return;
    const float on = std::max (top - 34.0f, std::min (flo + 12.0f, top - 12.0f)), off = std::max (top - 48.0f, std::min (flo + 6.0f, top - 18.0f));
    const int n = (int) e.size();
    for (int i = 0; i < n;)
    {
        if (e[(size_t) i] < on) { ++i; continue; }
        int a = i; while (a > 0 && e[(size_t) a - 1] > off && e[(size_t) a - 1] <= e[(size_t) a] + 1.0f && i - a < 60) --a;
        int b = i, quiet = 0; bool again = false;
        for (; b < n; ++b)
        {
            quiet = e[(size_t) b] < off ? quiet + 1 : 0;
            if (quiet > 12) break;
            // struck again: 8 dB up within 25 ms, well after the start
            if (b - i > 40 && b + 5 < n && e[(size_t) b + 5] > e[(size_t) b] + 8.0f && e[(size_t) b + 5] > on) { again = true; break; }
        }
        const int len = b - a;
        if (len > 36)   // 180 ms
        {
            Note N; const int pre = std::min (a, 10), post = again ? 0 : std::min (n - b, 4);
            N.x.assign (x.begin() + (a - pre) * kStep, x.begin() + (b + post) * kStep); N.on = pre * kStep; N.floorDb = flo; N.hint = hint;
            if (N.x.size() > (size_t) (8.0 * kSr)) N.x.resize ((size_t) (8.0 * kSr));
            N.env = envelope (N.x);
            out.push_back (std::move (N));
        }
        i = again ? b + 1 : b + 1;
    }
}

// the difference function of a window (de Cheveigne and Kawahara), by way of the autocorrelation
void difference (const float* x, long avail, int W, int maxLag, std::vector<float>& d)
{
    int N = 1; while (N < 2 * W + maxLag) N <<= 1;
    std::vector<cf> a ((size_t) N), b ((size_t) N);
    for (int i = 0; i < W + maxLag; ++i) { const float v = i < avail ? x[i] : 0.0f; b[(size_t) i] = v; if (i < W) a[(size_t) i] = v; }
    fft (a); fft (b); for (int i = 0; i < N; ++i) a[(size_t) i] = std::conj (a[(size_t) i]) * b[(size_t) i];
    fft (a, true);
    std::vector<double> c ((size_t) (W + maxLag + 1), 0.0); for (int i = 0; i < W + maxLag; ++i) { const float v = i < avail ? x[i] : 0.0f; c[(size_t) i + 1] = c[(size_t) i] + (double) v * v; }
    d.assign ((size_t) maxLag, 0.0f); double run = 0.0;
    for (int t = 1; t < maxLag; ++t)
    {
        const double v = std::max (0.0, c[(size_t) W] + c[(size_t) (t + W)] - c[(size_t) t] - 2.0 * a[(size_t) t].real());
        run += v; d[(size_t) t] = run > 1.0e-14 ? (float) (v * t / run) : 1.0f;
    }
    d[0] = 1.0f;
}
float refineLag (const std::vector<float>& d, int t)
{
    if (t < 2 || t + 1 >= (int) d.size()) return (float) t;
    const float a = d[(size_t) t - 1], b = d[(size_t) t], c = d[(size_t) t + 1], q = a - 2.0f * b + c;
    return (float) t + (q > 1.0e-9f ? 0.5f * (a - c) / q : 0.0f);
}

bool findPitch (Note& N)
{
    const int n = (int) N.env.size(); const long len = (long) N.x.size();
    int pk = 0; for (int i = 0; i < n; ++i) if (N.env[(size_t) i] > N.env[(size_t) pk]) pk = i;
    // first the note as a whole: several windows vote
    const int maxLag = (int) (kSr / 27.0), W = 4096; std::vector<float> d, acc ((size_t) maxLag, 0.0f); int used = 0;
    const int from = std::max (N.on / kStep + 8, std::min (pk, N.on / kStep + 30)), to = n - 6;
    for (int k = 0; k < 9; ++k)
    {
        const int i = from + (to - from) * k / 9; if (i < 0 || i >= n || N.env[(size_t) i] < N.env[(size_t) pk] - 30.0f) continue;
        const long at = (long) i * kStep; if (at + W + maxLag > len + 1200) continue;
        difference (N.x.data() + at, len - at, W, maxLag, d); for (int t = 0; t < maxLag; ++t) acc[(size_t) t] += std::min (d[(size_t) t], 1.5f); ++used;
    }
    if (used == 0) { const long at = std::max (0L, std::min ((long) from * kStep, len - W)); difference (N.x.data() + at, len - at, W, maxLag, d); acc = d; used = 1; }
    for (auto& v : acc) v /= (float) used;
    const int minLag = (int) (kSr / 3200.0); float best = 2.0f; int bt = 0;
    for (int t = minLag; t + 1 < maxLag; ++t) if (acc[(size_t) t] < acc[(size_t) t - 1] && acc[(size_t) t] <= acc[(size_t) t + 1] && acc[(size_t) t] < best) { best = acc[(size_t) t]; bt = t; }
    if (bt == 0 || best > 0.55f) return false;
    for (int t = minLag; t < bt; ++t)   // the first dip that is nearly as deep: not an octave below
        if (acc[(size_t) t] < acc[(size_t) t - 1] && acc[(size_t) t] <= acc[(size_t) t + 1] && acc[(size_t) t] < best + 0.08f + 0.12f * best) { bt = t; break; }
    N.f0 = (float) (kSr / refineLag (acc, bt));
    // then through time, close to it
    const int w = std::clamp ((int) (2.6 * kSr / N.f0), 700, 4096), lo = std::max (2, (int) (kSr / N.f0 / 1.13)), hi = (int) (kSr / N.f0 * 1.13) + 2;
    N.f.assign ((size_t) n, 0.0f);
    for (int i = 0; i < n; ++i)
    {
        const long at = (long) i * kStep - w / 2 - hi / 2; if (at < 0 || at + w + hi > len || N.env[(size_t) i] < N.env[(size_t) pk] - 38.0f) continue;
        difference (N.x.data() + at, len - at, w, hi + 2, d);
        int t0 = lo; for (int t = lo; t <= hi; ++t) if (d[(size_t) t] < d[(size_t) t0]) t0 = t;
        if (d[(size_t) t0] < 0.5f && t0 > lo && t0 < hi) N.f[(size_t) i] = (float) (kSr / refineLag (d, t0));
    }
    std::vector<float> good; for (float v : N.f) if (v > 0.0f) good.push_back (v);
    if (good.size() < 12) return false;
    N.f0 = median (good);
    // stray frames, then gaps
    for (int i = 0; i < n; ++i) if (N.f[(size_t) i] > 0.0f)
    { std::vector<float> m; for (int j = std::max (0, i - 3); j <= std::min (n - 1, i + 3); ++j) if (N.f[(size_t) j] > 0.0f) m.push_back (N.f[(size_t) j]); const float c = median (m); if (std::fabs (std::log2 (N.f[(size_t) i] / c)) > 0.05f) N.f[(size_t) i] = c; }
    int last = -1; for (int i = 0; i < n; ++i) if (N.f[(size_t) i] > 0.0f) { for (int j = last + 1; j < i; ++j) N.f[(size_t) j] = last < 0 ? N.f[(size_t) i] : N.f[(size_t) last] + (N.f[(size_t) i] - N.f[(size_t) last]) * (float) (j - last) / (float) (i - last); last = i; }
    for (int j = last + 1; j < n; ++j) N.f[(size_t) j] = N.f[(size_t) last];
    return true;
}

void shape (Note& N)
{
    const int n = (int) N.env.size(), o = N.on / kStep; int pk = o;
    for (int i = o; i < n; ++i) if (N.env[(size_t) i] > N.env[(size_t) pk]) pk = i;
    // attack: from 10 dB under what it reaches within the first 400 ms to 2.5 dB under
    float early = -200.0f; for (int i = o; i < std::min (n, o + 80); ++i) early = std::max (early, N.env[(size_t) i]);
    int a = o, b = o; while (b < n - 1 && N.env[(size_t) b] < early - 2.5f) ++b; a = b; while (a > 0 && N.env[(size_t) a] > early - 14.0f) --a;
    N.attackMs = 5.0f * (float) std::max (1, b - a);
    // does it die away by itself? a straight line through the level from its peak on
    double sx = 0, sy = 0, sxx = 0, sxy = 0, syy = 0; int m = 0; const int end = n - 14;
    int lastUp = pk; for (int i = pk; i < end; ++i) if (N.env[(size_t) i] > N.env[(size_t) pk] - 45.0f && N.env[(size_t) i] > N.floorDb + 4.0f) lastUp = i;
    for (int i = pk + 4; i < std::min (end, lastUp); ++i) { const double t = 0.005 * (i - pk), y = N.env[(size_t) i]; sx += t; sy += y; sxx += t * t; sxy += t * y; syy += y * y; ++m; }
    if (m > 24) { const double v = m * sxx - sx * sx, r = (m * sxy - sx * sy); N.slope = (float) (r / std::max (v, 1.0e-9)); const double r2 = r * r / std::max (v * (m * syy - sy * sy), 1.0e-9); N.plucked = N.slope < -4.5f && r2 > 0.72 && 5 * (pk - o) < 90 && N.attackMs < 45.0f;
        // or slower, but always downwards: each quarter softer than the one before
        if (! N.plucked && N.attackMs < 32.0f && 5 * (pk - o) < 110 && lastUp - pk > 60)
        { float q[4]; for (int k = 0; k < 4; ++k) { const int a0 = pk + (lastUp - pk) * k / 4, a1 = pk + (lastUp - pk) * (k + 1) / 4; q[k] = median (std::vector<float> (N.env.begin() + a0, N.env.begin() + a1)); } N.plucked = q[0] > q[1] + 1.0f && q[1] > q[2] + 0.6f && q[2] > q[3] + 0.3f && q[0] - q[3] > 6.0f; }
    }
    // the steady part: after the attack, until it is let go
    if (N.plucked) { N.s0 = b + 3; N.s1 = std::max (N.s0 + 12, std::min (n - 6, b + 60)); return; }
    std::vector<float> mid (N.env.begin() + std::min (n - 1, b + 16), N.env.begin() + std::max (std::min (n - 1, b + 16) + 1, n - 8)); const float lv = median (mid);
    N.s0 = std::min (b + 20, n - 14); N.s1 = n - 1; while (N.s1 > N.s0 + 10 && N.env[(size_t) N.s1] < lv - 5.0f) --N.s1;
    N.s1 = std::max (N.s0 + 10, N.s1 - 8);
}

// every harmonic, and the noise halfway between them. The note is first straightened: read at a speed that
// follows its pitch, so that vibrato doesn't smear the high harmonics.
void harmonics (Note& N)
{
    int per = 64; while ((double) per < 1.02 * kSr / N.f0) per <<= 1;
    const int M = std::max (12, std::min (32, (int) std::ceil (0.07 * N.f0))) >= 24 ? 32 : 16, F = per * M;
    // positions in the recording at equal steps of phase
    const long len = (long) N.x.size(); std::vector<double> pos; pos.reserve ((size_t) (len * 1.3)); double p = 13.0; const double dphi = 1.0 / per;
    while (p < (double) len - 14.0)
    {
        pos.push_back (p); const double i = p / kStep; const int j = std::min ((int) N.f.size() - 1, std::max (0, (int) i)); const int j1 = std::min ((int) N.f.size() - 1, j + 1);
        const double f = N.f[(size_t) j] + (N.f[(size_t) j1] - N.f[(size_t) j]) * (i - j); p += dphi * kSr / std::max (f, 20.0);
    }
    static const Sinc sinc (0.97f);
    std::vector<float> y (pos.size()); for (size_t i = 0; i < pos.size(); ++i) y[i] = sinc.at (N.x.data(), len, pos[i]);
    N.K = std::max (1, std::min (160, (int) (0.44 * kSr / N.f0))); const int K = N.K;
    std::vector<float> win ((size_t) F); double ws = 0; for (int i = 0; i < F; ++i) { win[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * kPiF * ((float) i + 0.5f) / (float) F); ws += (double) win[(size_t) i] * win[(size_t) i]; }
    std::vector<double> sh ((size_t) K, 0.0), sn ((size_t) K, 0.0); double cnt = 0; std::vector<cf> a ((size_t) F);
    const int hop = std::max (per * M / 4, 1); N.hop = (float) (hop / (double) per / N.f0); N.ht.clear();
    for (size_t at = 0; at + (size_t) F <= y.size(); at += (size_t) hop)
    {
        const double centre = pos[at + (size_t) F / 2] / kStep;
        const bool steady = centre >= N.s0 && centre <= N.s1;
        if (! steady && ! N.plucked) continue;
        for (int i = 0; i < F; ++i) a[(size_t) i] = cf (y[at + (size_t) i] * win[(size_t) i], 0.0f);
        fft (a);
        auto P = [&] (int b) { return b < 0 || b >= F / 2 ? 0.0 : (double) std::norm (a[(size_t) b]); };
        std::vector<float> row ((size_t) K);
        for (int k = 1; k <= K; ++k)
        {
            const int c = k * M; if (c + M / 2 >= F / 2) { row[(size_t) k - 1] = -200.0f; continue; }
            double h = 0; for (int b = c - 2; b <= c + 2; ++b) h += P (b);
            double q = 0; int qn = 0; for (int b = c - M / 2 - M / 8; b <= c - M / 2 + M / 8; ++b) { q += P (b); ++qn; } for (int b = c + M / 2 - M / 8; b <= c + M / 2 + M / 8; ++b) { q += P (b); ++qn; }
            q /= qn;                                              // noise in one bin
            h = std::max (0.0, h - 5.0 * q);
            const double sc = 2.0 / (ws * F);                     // to the power of the signal
            row[(size_t) k - 1] = dbOf (h * sc);
            if (steady) { sh[(size_t) k - 1] += h * sc; sn[(size_t) k - 1] += q * M * sc; }   // noise in a band one harmonic wide
        }
        if (steady) cnt += 1.0;
        if (N.plucked) N.ht.push_back (row);
    }
    if (cnt < 1.0) { N.K = 0; return; }
    N.h.resize ((size_t) K); N.nz.resize ((size_t) K); for (int k = 0; k < K; ++k) { N.h[(size_t) k] = (float) (sh[(size_t) k] / cnt); N.nz[(size_t) k] = (float) (sn[(size_t) k] / cnt); }
    // what the room and the microphone add on their own is not part of the instrument
}

// solves A x = b for a symmetric positive matrix
bool solve (std::vector<double>& A, std::vector<double>& b, int n)
{
    for (int j = 0; j < n; ++j)
    {
        double d = A[(size_t) (j * n + j)]; for (int k = 0; k < j; ++k) d -= A[(size_t) (j * n + k)] * A[(size_t) (j * n + k)];
        if (d <= 1.0e-12) return false;
        d = std::sqrt (d); A[(size_t) (j * n + j)] = d;
        for (int i = j + 1; i < n; ++i) { double s = A[(size_t) (i * n + j)]; for (int k = 0; k < j; ++k) s -= A[(size_t) (i * n + k)] * A[(size_t) (j * n + k)]; A[(size_t) (i * n + j)] = s / d; }
    }
    for (int i = 0; i < n; ++i) { double s = b[(size_t) i]; for (int k = 0; k < i; ++k) s -= A[(size_t) (i * n + k)] * b[(size_t) k]; b[(size_t) i] = s / A[(size_t) (i * n + i)]; }
    for (int i = n; i-- > 0;) { double s = b[(size_t) i]; for (int k = i + 1; k < n; ++k) s -= A[(size_t) (k * n + i)] * b[(size_t) k]; b[(size_t) i] = s / A[(size_t) (i * n + i)]; }
    return true;
}

// the body: points of its response, plus what belongs to the harmonic's number
struct Fit { static constexpr int J = 34; float c[J] {}, even = 0.0f, h1 = 0.0f, resid = 0.0f; float lo = 100.0f, hi = 8000.0f; static float hz (int j) { return 55.0f * std::exp2 ((float) j / 4.0f); } };   // 55 Hz to 16.7 kHz, four to the octave

template <typename LevelOf> Fit fitBody (const std::vector<Note*>& notes, LevelOf&& level, float smooth)
{
    Fit R; const int J = Fit::J, U = J + 2 + (int) notes.size(); std::vector<double> A ((size_t) (U * U), 0.0), b ((size_t) U, 0.0); std::vector<double> A0;
    float lo = 1.0e9f, hi = 0.0f;
    struct Obs { int n, j; float x, e, l, w; bool first; }; std::vector<Obs> obs;
    for (size_t q = 0; q < notes.size(); ++q)
        for (int k = 1; k <= notes[q]->K; ++k)
        {
            float w = 1.0f; const float l = level (*notes[q], k, w); if (w <= 0.0f) continue;
            const float f = notes[q]->f0 * (float) k, x = std::log2 (f / 55.0f) * 4.0f; if (x < 0.0f || x >= (float) (J - 1)) continue;
            obs.push_back ({ (int) q, (int) x, x - (float) (int) x, (k & 1) == 0 && k <= 12 ? 1.0f - (float) k / 14.0f : 0.0f, l + 6.0f * std::log2 ((float) k), w, k == 1 }); lo = std::min (lo, f); hi = std::max (hi, f);
        }
    if (obs.empty()) return R;
    std::vector<float> rw (obs.size(), 1.0f); std::vector<double> sol;
    for (int pass = 0; pass < 4; ++pass)
    {
        std::fill (A.begin(), A.end(), 0.0); std::fill (b.begin(), b.end(), 0.0);
        for (size_t i = 0; i < obs.size(); ++i)
        {
            const auto& o = obs[i]; const int id[5] = { o.j, o.j + 1, J, J + 1, J + 2 + o.n }; const double v[5] = { 1.0 - o.x, o.x, o.e, o.first ? 1.0 : 0.0, 1.0 }, w = o.w * rw[i];
            for (int r = 0; r < 5; ++r) { b[(size_t) id[r]] += w * v[r] * o.l; for (int c = 0; c < 5; ++c) A[(size_t) (id[r] * U + id[c])] += w * v[r] * v[c]; }
        }
        for (int j = 1; j + 1 < J; ++j) { const int id[3] = { j - 1, j, j + 1 }; const double v[3] = { 1, -2, 1 }; for (int r = 0; r < 3; ++r) for (int c = 0; c < 3; ++c) A[(size_t) (id[r] * U + id[c])] += smooth * v[r] * v[c]; }
        for (int j = 0; j < J; ++j) A[(size_t) (j * U + j)] += 0.01;                                    // the offset between curve and notes
        const double shy = 3.0 + 14.0 / (double) notes.size();                                          // odd and even, first harmonic: only if the notes insist
        A[(size_t) (J * U + J)] += shy; A[(size_t) ((J + 1) * U + J + 1)] += shy * 0.5; for (int q = 0; q < (int) notes.size(); ++q) A[(size_t) ((J + 2 + q) * U + J + 2 + q)] += 1.0e-6;
        auto M = A; sol = b; if (! solve (M, sol, U)) return R;
        double s2 = 0, sw = 0; std::vector<float> ab;
        for (size_t i = 0; i < obs.size(); ++i) { const auto& o = obs[i]; const double e = o.l - ((1.0 - o.x) * sol[(size_t) o.j] + o.x * sol[(size_t) o.j + 1] + o.e * sol[(size_t) J] + (o.first ? sol[(size_t) J + 1] : 0.0) + sol[(size_t) (J + 2 + o.n)]); ab.push_back ((float) std::fabs (e)); s2 += o.w * e * e; sw += o.w; }
        const float sc = std::max (1.0f, 1.5f * median (ab)); for (size_t i = 0; i < obs.size(); ++i) rw[i] = 1.0f / (1.0f + (ab[i] / (2.5f * sc)) * (ab[i] / (2.5f * sc)));   // outliers count less
        R.resid = (float) std::sqrt (s2 / std::max (sw, 1.0e-9));
    }
    for (int j = 0; j < J; ++j) R.c[j] = (float) sol[(size_t) j];
    R.even = (float) sol[(size_t) J]; R.h1 = (float) sol[(size_t) J + 1]; R.lo = lo; R.hi = hi;
    // nothing was heard out there: let it fall away
    float cl = 0.0f, ch = 0.0f; int jl = (int) std::ceil (std::log2 (lo / 55.0f) * 4.0f), jh = (int) std::floor (std::log2 (hi / 55.0f) * 4.0f); jl = std::clamp (jl, 0, J - 1); jh = std::clamp (jh, jl, J - 1); cl = R.c[jl]; ch = R.c[jh];
    for (int j = 0; j < jl; ++j) R.c[j] = cl - 1.5f * (float) (jl - j); for (int j = jh + 1; j < J; ++j) R.c[j] = ch - 3.5f * (float) (j - jh);
    float ref = 0; int rn = 0; for (int j = 0; j < J; ++j) if (Fit::hz (j) > 250.0f && Fit::hz (j) < 1300.0f) { ref += R.c[j]; ++rn; } ref /= (float) std::max (1, rn); for (float& v : R.c) v = clampf (v - ref, -70.0f, 40.0f);
    return R;
}


// ---------------------------------------------------------------- how loudly each note was played
// Told by whoever dropped the files, or heard: the level against what is usual at that height. 0.2 soft, 0.55 medium, 0.9 loud
void loudness (std::vector<Note*>& notes)
{
    std::vector<float> x, y;
    for (auto* N : notes) { double t = 0; for (float h : N->h) t += h; N->power = dbOf (t); x.push_back (std::log2 (N->f0 / 220.0f)); y.push_back (N->power); }
    std::vector<float> g; for (size_t i = 0; i < x.size(); ++i) for (size_t j = i + 1; j < x.size(); ++j) if (std::fabs (x[j] - x[i]) > 0.3f) g.push_back ((y[j] - y[i]) / (x[j] - x[i]));
    const float slope = g.size() > 12 ? clampf (median (g), -4.0f, 4.0f) : 0.0f; for (size_t i = 0; i < x.size(); ++i) y[i] -= slope * x[i];
    const float lo = percentile (y, 0.1f), hi = percentile (y, 0.92f), range = hi - lo;
    bool told = false; for (auto* N : notes) told = told || N->hint >= 0;
    // a take of soft and loud notes covers 10 dB or more; less than that is how evenly somebody plays
    for (size_t i = 0; i < notes.size(); ++i)
    {
        auto& N = *notes[i];
        if (N.hint >= 0) N.dyn = N.hint == 0 ? 0.2f : N.hint == 1 ? 0.55f : 0.9f;
        else if (told || range < 9.0f || notes.size() < 4) N.dyn = 0.55f;
        else N.dyn = clampf (0.2f + 0.7f * (y[i] - lo) / std::max (range, 14.0f) + (range < 14.0f ? 0.35f * (1.0f - range / 14.0f) : 0.0f), 0.12f, 0.95f);
    }
}

// what louder does to a harmonic when nobody has shown it: the same as spectrum() in World.h
float usual (const world::Def& D, float f, int k, float dyn) { return world::Tables::at (D.loud, f) * (dyn - 0.5f) - D.soft * (1.0f - dyn) * std::log2 ((float) k); }

// ---------------------------------------------------------------- height and loudness
// What the body and one fixed source leave unexplained, spread over a grid. Smooth, and nothing where nothing was heard.
template <typename LevelOf> float fitGrid (const std::vector<Note*>& notes, LevelOf&& level, const Fit& F, const world::Def& D, players::Grid& G)
{
    using namespace players::data;
    float lo = 200.0f, hi = 0.0f; for (auto* N : notes) { const float m = 69.0f + 12.0f * std::log2 (N->f0 / 440.0f); lo = std::min (lo, m); hi = std::max (hi, m); }
    int heights = 0; { std::vector<float> h; for (auto* N : notes) h.push_back (12.0f * std::log2 (N->f0)); std::sort (h.begin(), h.end()); for (size_t i = 0; i < h.size(); ++i) heights += i == 0 || h[i] > h[i - 1] + 0.7f; }
    const int R = std::clamp (std::min ((int) std::lround ((hi - lo) / 5.0f) + 1, (2 * heights) / 3 + 1), 1, kReg), U = R * kDyn * kKnots;   // no finer than the notes are spread
    float lk[kKnots]; for (int i = 0; i < kKnots; ++i) lk[i] = std::log2 (kKnot[i]);
    struct Obs { int n; int id[8]; float v[8]; float e, w; bool most; }; std::vector<Obs> obs;
    auto fixed = [&F, &D] (float f, int k, float dyn)
    {
        const float x = clampf (std::log2 (f / 55.0f) * 4.0f, 0.0f, (float) Fit::J - 1.001f); const int j = (int) x;
        return F.c[j] + (x - (float) j) * (F.c[j + 1] - F.c[j]) - 6.0f * std::log2 ((float) k) + ((k & 1) == 0 && k <= 12 ? D.even * (1.0f - (float) k / 14.0f) : 0.0f) + (k == 1 ? D.h1 : 0.0f) + usual (D, f, k, dyn);
    };
    for (size_t q = 0; q < notes.size(); ++q)
    {
        const auto& N = *notes[q]; const float m = 69.0f + 12.0f * std::log2 (N.f0 / 440.0f), r = R > 1 ? clampf ((m - lo) / (hi - lo), 0.0f, 1.0f) * (float) (R - 1) : 0.0f; const int r0 = std::min (std::max (0, R - 2), (int) r), r1 = std::min (r0 + 1, R - 1); const float rx = r - (float) r0;
        const int d0 = N.dyn < kDynAt[1] ? 0 : 1; const float dx = clampf ((N.dyn - kDynAt[d0]) / (kDynAt[d0 + 1] - kDynAt[d0]), 0.0f, 1.0f);
        for (int k = 1; k <= std::min (N.K, kMaxPartials); ++k)
        {
            float w = 1.0f, l = level (N, k, w); const bool most = w < 0.5f / (1.0f + 0.04f * (float) k);   // drowned in the noise: all that is known is how loud it can be at most
            if (most) { l = dbOf (std::max (N.h[(size_t) k - 1], N.nz[(size_t) k - 1])); w = 0.35f / (1.0f + 0.04f * (float) k); if (l < -140.0f) continue; }
            const float x = std::log2 ((float) k); int i = 1; while (i < kKnots - 1 && x > lk[i]) ++i; const float kx = clamp01 ((x - lk[i - 1]) / (lk[i] - lk[i - 1]));
            Obs o; o.n = (int) q; o.e = l - fixed (N.f0 * (float) k, k, N.dyn); o.w = w; o.most = most; int c = 0;
            for (int a = 0; a < 2; ++a) for (int b = 0; b < 2; ++b) for (int g = 0; g < 2; ++g) { o.id[c] = ((a ? r1 : r0) * kDyn + d0 + b) * kKnots + i - 1 + g; o.v[c++] = (a ? rx : 1.0f - rx) * (b ? dx : 1.0f - dx) * (g ? kx : 1.0f - kx); }
            obs.push_back (o);
        }
    }
    std::vector<float> off (notes.size(), 0.0f); std::vector<double> sol ((size_t) U, 0.0); float left = 0.0f;
    for (int pass = 0; pass < 4; ++pass)
    {
        // each note's own level, then the grid
        for (size_t q = 0; q < notes.size(); ++q) { double s = 0, w = 0; for (const auto& o : obs) if (o.n == (int) q && ! o.most) { double p = 0; for (int c = 0; c < 8; ++c) p += o.v[c] * sol[(size_t) o.id[c]]; const double e = o.e - p, z = o.w / (1.0 + std::pow ((e - off[q]) / 8.0, 2.0) * (pass > 0 ? 1.0 : 0.0)); s += z * e; w += z; } off[q] = w > 0 ? (float) (s / w) : 0.0f; }
        std::vector<double> A ((size_t) (U * U), 0.0), b ((size_t) U, 0.0); double s2 = 0, sw = 0;
        for (const auto& o : obs)
        {
            double p = 0; for (int c = 0; c < 8; ++c) p += o.v[c] * sol[(size_t) o.id[c]]; const double e = o.e - off[(size_t) o.n], r = e - p; if (o.most && (r > 0.0 || pass == 0)) continue; const double w = o.w / (1.0 + (r / 7.0) * (r / 7.0)); if (! o.most) { s2 += o.w * r * r; sw += o.w; }
            for (int x = 0; x < 8; ++x) if (o.v[x] > 0.0f) { b[(size_t) o.id[x]] += w * o.v[x] * e; for (int y = 0; y < 8; ++y) A[(size_t) (o.id[x] * U + o.id[y])] += w * o.v[x] * o.v[y]; }
        }
        left = (float) std::sqrt (s2 / std::max (sw, 1.0e-9));
        auto pen = [&A, U] (std::initializer_list<int> id, std::initializer_list<double> v, double l) { for (size_t x = 0; x < id.size(); ++x) for (size_t y = 0; y < id.size(); ++y) A[(size_t) (id.begin()[x] * U + id.begin()[y])] += l * v.begin()[x] * v.begin()[y]; };
        auto at = [] (int r, int d, int k) { return (r * kDyn + d) * kKnots + k; };
        for (int r = 0; r < R; ++r) for (int d = 0; d < kDyn; ++d) for (int k = 0; k < kKnots; ++k)
        {
            pen ({ at (r, d, k) }, { 1.0 }, 0.22);
            if (k >= 6 && k + 1 < kKnots) pen ({ at (r, d, k - 1), at (r, d, k), at (r, d, k + 1) }, { 1, -2, 1 }, 1.2);
            if (r + 1 < R) pen ({ at (r, d, k), at (r + 1, d, k) }, { 1, -1 }, 0.25);
            if (r > 0 && r + 1 < R) pen ({ at (r - 1, d, k), at (r, d, k), at (r + 1, d, k) }, { 1, -2, 1 }, 0.8);
            if (d + 1 < kDyn) pen ({ at (r, d, k), at (r, d + 1, k) }, { 1, -1 }, 0.5);
        }
        if (! solve (A, b, U)) return left; sol = b;
    }
    std::vector<float> v ((size_t) U);
    for (int r = 0; r < R; ++r) for (int d = 0; d < kDyn; ++d)
    {
        const float f0 = 440.0f * std::exp2 (((R > 1 ? lerpf (lo, hi, (float) r / (float) (R - 1)) : lo) - 69.0f) / 12.0f); float* q = v.data() + (r * kDyn + d) * kKnots, top = -300.0f;
        for (int i = 0; i < kKnots; ++i)
        {
            const int k = (int) kKnot[i]; const float ev = (k & 1) == 0 && k <= 12 ? D.even * (1.0f - (float) k / 14.0f) : 0.0f;
            q[i] = -6.0f * std::log2 ((float) k) + ev + (k == 1 ? D.h1 : 0.0f) + usual (D, f0 * (float) k, k, kDynAt[d]) + clampf ((float) sol[(size_t) ((r * kDyn + d) * kKnots + i)], -24.0f, 24.0f); top = std::max (top, q[i]);
        }
        for (int i = 0; i < kKnots; ++i) q[i] = std::max (q[i] - top, -120.0f);
    }
    players::spread (v.data(), R, lo, hi, G);
    return left;
}

// ---------------------------------------------------------------- how a note begins, and how still it is held
struct Begin { bool ok = false; float ms = 100.0f; float part[players::data::kParts][players::data::kTimes] {}; bool has[players::data::kParts] {}; float slow[players::data::kParts] {}, fast[players::data::kParts] {}; };
Begin beginning (const Note& N)
{
    using namespace players::data; Begin B; static const int first[kParts + 1] = { 1, 2, 3, 5, 8, 13, 21 };
    int per = 32; while ((double) per < 1.02 * kSr / N.f0) per <<= 1; int M = 4; while ((double) M / N.f0 < 0.010) M <<= 1; const int F = per * M;
    // straightened, as in harmonics(), from a little before the start
    const long len = (long) N.x.size(); std::vector<float> y; std::vector<double> at; double p = std::max (13.0, (double) N.on - 0.03 * kSr); static const Sinc sinc (0.97f);
    while (p < (double) len - 14.0) { at.push_back (p); y.push_back (sinc.at (N.x.data(), len, p)); const double i = p / kStep; const int j = std::min ((int) N.f.size() - 1, (int) i), j1 = std::min ((int) N.f.size() - 1, j + 1); p += kSr / std::max (N.f[(size_t) j] + (N.f[(size_t) j1] - N.f[(size_t) j]) * (i - j), 20.0) / per; }
    const int hop = std::max (1, (int) (0.004 * N.f0 * per)), T = ((int) y.size() - F) / hop; if (T < 40) return B;
    std::vector<cf> a ((size_t) F); std::vector<float> win ((size_t) F); for (int i = 0; i < F; ++i) win[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * kPiF * ((float) i + 0.5f) / (float) F);
    std::vector<std::array<float, kParts + 1>> e ((size_t) T); std::vector<float> ms ((size_t) T);
    for (int t = 0; t < T; ++t)
    {
        for (int i = 0; i < F; ++i) a[(size_t) i] = cf (y[(size_t) (t * hop + i)] * win[(size_t) i], 0.0f);
        fft (a); auto& r = e[(size_t) t]; r.fill (0.0f); ms[(size_t) t] = (float) (1000.0 * (at[(size_t) (t * hop + F / 2)] - N.on) / kSr);
        for (int k = 1; k <= std::min (N.K, 40); ++k) { const int c = k * M; if (c + 1 >= F / 2) break; const float q = std::norm (a[(size_t) c - 1]) + std::norm (a[(size_t) c]) + std::norm (a[(size_t) c + 1]); r[kParts] += q; for (int g = 0; g < kParts; ++g) if (k >= first[g] && k < first[g + 1]) r[(size_t) g] += q; }
        for (float& v : r) v = std::sqrt (v);
    }
    const float t0 = 1000.0f * (float) (N.s0 * kStep - N.on) / (float) kSr, t1 = 1000.0f * (float) (N.s1 * kStep - N.on) / (float) kSr;
    std::array<float, kParts + 1> held {}; for (int g = 0; g <= kParts; ++g) { std::vector<float> v; for (int t = 0; t < T; ++t) if (ms[(size_t) t] > t0 && ms[(size_t) t] < t1) v.push_back (e[(size_t) t][(size_t) g]); if (v.size() < 8) return B; held[(size_t) g] = std::max (median (v), 1.0e-9f); }
    int o = 0; while (o < T - 2 && e[(size_t) o][kParts] < 0.1f * held[kParts]) ++o; int n = o; while (n < T - 2 && e[(size_t) n][kParts] < 0.9f * held[kParts]) ++n;
    int most = o; while (most < T - 2 && e[(size_t) most][kParts] < 0.7f * held[kParts]) ++most;
    // (a player who goes on swelling has long begun: then it is the time to most of it that counts)
    B.ms = std::max (6.0f, std::min (ms[(size_t) n] - ms[(size_t) o], 2.1f * (ms[(size_t) most] - ms[(size_t) o]))); if (B.ms > 900.0f) return B;
    for (int g = 0; g < kParts; ++g)
    {
        B.has[g] = held[(size_t) g] > 0.006f * held[kParts];
        for (int i = 0; i < kTimes; ++i) { const float want = ms[(size_t) o] + kTime[i] * B.ms; int t = o; while (t < T - 2 && ms[(size_t) t + 1] < want) ++t; const float x = clamp01 ((want - ms[(size_t) t]) / std::max (0.01f, ms[(size_t) t + 1] - ms[(size_t) t])); B.part[g][i] = clampf (lerpf (e[(size_t) t][(size_t) g], e[(size_t) t + 1][(size_t) g], x) / held[(size_t) g], 0.0f, 1.6f); }
        // restlessness: the level in dB, against its own average over 0.4 s, and what is quicker than that average over 80 ms
        std::vector<float> d; for (int t = 0; t < T; ++t) if (ms[(size_t) t] > t0 && ms[(size_t) t] < t1) d.push_back (20.0f * std::log10 (std::max (e[(size_t) t][(size_t) g], 1.0e-9f))); const int m = (int) d.size(); if (m < 60) continue;
        auto mean = [&d, m] (int i, int w) { float s = 0; int c = 0; for (int j = std::max (0, i - w); j <= std::min (m - 1, i + w); ++j) { s += d[(size_t) j]; ++c; } return s / (float) c; };
        double ss = 0, sf = 0; for (int i = 0; i < m; ++i) { const float q = mean (i, 10); const float l = q - mean (i, 75), f = d[(size_t) i] - q; ss += l * l; sf += f * f; } B.slow[g] = (float) std::sqrt (ss / m); B.fast[g] = (float) std::sqrt (sf / m);
    }
    B.ok = true; return B;
}

// the beginnings of all notes together, by loudness and height; what wasn't heard comes from what was
bool beginnings (const std::vector<Note*>& notes, const players::Model& usualOne, players::Model& M)
{
    using namespace players::data; struct One { Begin b; float dyn, place; }; std::vector<One> all; float lo = 1.0e9f, hi = 0.0f; for (auto* N : notes) { lo = std::min (lo, N->f0); hi = std::max (hi, N->f0); }
    for (auto* N : notes) { auto b = beginning (*N); if (b.ok) all.push_back ({ b, N->dyn, hi > lo * 1.02f ? std::log2 (N->f0 / lo) / std::log2 (hi / lo) : 0.5f }); }
    if (all.empty()) return false;
    std::vector<float> med; for (const auto& o : all) med.push_back (o.b.ms / std::max (4.0f, players::startMs (usualOne.start, o.place, o.dyn))); const float pace = clampf (median (med), 0.12f, 8.0f);   // against the relative: how much slower or quicker
    M.start = usualOne.start;
    for (int d = 0; d < kDyn; ++d) for (int g = 0; g < 2; ++g)
    {
        // near notes count most; the relative fills in where there are none
        double w = 0.0, m = 0.0; for (const auto& o : all) { const float a = (o.dyn - kDynAt[d]) / 0.22f, c = (o.place - (float) g) / 0.55f; const double q = std::exp (-0.5 * (double) (a * a + c * c)); w += q; m += q * std::log (o.b.ms); }
        const double far = 0.35; M.start.ms[d][g] = clampf ((float) std::exp ((m + far * std::log (usualOne.start.ms[d][g] * pace)) / (w + far)), 5.0f, 900.0f);
        for (int p = 0; p < kParts; ++p) for (int t = 0; t < kTimes; ++t)
        {
            double v = 0.3 * usualOne.start.part[d][g][p][t], c = 0.3; for (const auto& o : all) if (o.b.has[p]) { const float a = (o.dyn - kDynAt[d]) / 0.3f, h = (o.place - (float) g) / 0.7f; const double q = std::exp (-0.5 * (double) (a * a + h * h)); v += q * o.b.part[p][t]; c += q; }
            M.start.part[d][g][p][t] = (float) (v / c);
        }
    }
    // restlessness: the medians, a little less than heard (vibrato and the body add their own)
    float s4 = 0.0f, f4 = 0.0f; { std::vector<float> s, f; for (const auto& o : all) if (o.b.has[3] && o.b.slow[3] + o.b.fast[3] > 0.0f) { s.push_back (o.b.slow[3]); f.push_back (o.b.fast[3]); } s4 = s.empty() ? usualOne.life.slow : median (s); f4 = f.empty() ? usualOne.life.fast : median (f); }
    M.life = usualOne.life; M.life.slow = clampf (0.85f * s4, 0.1f, 3.0f); M.life.fast = clampf (0.75f * f4, 0.1f, 3.0f);
    for (int p = 0; p < kParts; ++p) { std::vector<float> r; for (const auto& o : all) if (o.b.has[p] && o.b.slow[p] + o.b.fast[p] > 0.0f) r.push_back ((o.b.slow[p] + o.b.fast[p]) / std::max (0.2f, s4 + f4)); if (r.size() >= 2) M.life.at[p] = clampf (median (r), 0.05f, 2.2f); }
    M.slur = usualOne.slur;
    return true;
}

// ---------------------------------------------------------------- playing it back
// Thirds of an octave from 100 Hz: how strong, dB, between two moments
constexpr int kBandsP = 22; float bandHz (int b) { return 100.0f * std::exp2 ((float) b / 3.0f); }
bool bandsOf (const float* x, long n, float from, float to, float* db)
{
    const long a = (long) (from * kSr), b = std::min (n, (long) (to * kSr)); if (b - a < 2400) return false; int N = 1; while (N < b - a) N <<= 1;
    std::vector<cf> f ((size_t) N); for (long i = a; i < b; ++i) { const float u = (float) (i - a) / (float) (b - a), w = u < 0.06f ? smoothstep (u / 0.06f) : u > 0.7f ? smoothstep ((1.0f - u) / 0.3f) : 1.0f; f[(size_t) (i - a)] = x[i] * w; }
    fft (f); double p[kBandsP] {}; const double bin = kSr / N; for (int i = 1; i < N / 2; ++i) { const int j = (int) std::lround (3.0 * std::log2 (i * bin / 100.0)); if (j >= 0 && j < kBandsP) p[j] += std::norm (f[(size_t) i]); }
    for (int j = 0; j < kBandsP; ++j) db[j] = dbOf (p[j] / ((double) N * (double) (b - a))); return true;
}
void playString (const pluck::Def& d, const Mode* m, float hz, float vel, uint32_t seed, std::vector<float>& out)
{
    pluck::String s; s.prepare ((float) kSr, seed); Bell b[kBodyModes]; for (int i = 0; i < kBodyModes; ++i) b[i].set (std::min (m[i].hz, 0.42f * (float) kSr), m[i].q, m[i].db, (float) kSr);
    s.strike (d, hz, vel, 1.0f, 0.5f, 0.0f); s.gL = s.gR = 1.0f; float l[64], r[64];
    for (size_t at = 0; at + 64 <= out.size(); at += 64) { std::memset (l, 0, sizeof l); std::memset (r, 0, sizeof r); s.setPitch (hz, 64); s.process (l, r, 64, 1.0f, 1.0f); for (int i = 0; i < 64; ++i) { float x = l[i]; for (auto& q : b) x = q.process (x); out[at + (size_t) i] = x; } }
}
// Plays the string that was worked out, compares it with what was recorded, corrects the body, the edge of the pluck
// and how long the top rings, and does it again
float refine (const std::vector<Note*>& notes, Fit& F, own::Taught& I, const std::function<bool()>& stop)
{
    std::vector<Note*> some; for (auto* N : notes) if ((long) N->x.size() - N->on > (long) (0.45 * kSr)) some.push_back (N);
    std::sort (some.begin(), some.end(), [] (Note* a, Note* b) { return a->f0 < b->f0; }); if (some.size() > 12) { std::vector<Note*> k; for (int i = 0; i < 12; ++i) k.push_back (some[(size_t) i * some.size() / 12]); some.swap (k); }
    if (some.empty()) return 0.0f;
    const size_t n = some.size(); std::vector<std::array<float, kBandsP>> early (n), late (n), first (n); std::vector<bool> long_ (n);
    for (size_t i = 0; i < n; ++i) { auto& N = *some[i]; const float* x = N.x.data() + N.on; const long len = (long) N.x.size() - N.on; bandsOf (x, len, 0.0f, 0.12f, first[i].data()); bandsOf (x, len, 0.03f, 0.43f, early[i].data()); long_[i] = len > (long) (1.05 * kSr) && bandsOf (x, len, 0.65f, 1.05f, late[i].data()); }
    // Several places to pluck and every way to round the edge were guesses: keep whatever comes closest
    const float heard = I.pluck.t60, heardHf = I.pluck.t60Hf;   // the slopes themselves are the better witness: only so far from them
    pluck::Def best = I.pluck; Fit bestF = F; Mode bestM[kBodyModes]; std::copy (I.modes, I.modes + kBodyModes, bestM); float bestE = 1.0e9f; std::vector<float> y ((size_t) (1.06 * kSr));
    for (int pass = 0; pass < 7; ++pass)
    {
        if (stop()) return bestE;
        double re[kBandsP] {}, we[kBandsP] {}, top[3] {}, topW[3] {}, lowRate = 0, lowW = 0, hiRate = 0, hiW = 0, err = 0, errW = 0;
        for (size_t i = 0; i < n; ++i)
        {
            const auto& N = *some[i]; const float vel = N.dyn < 0.38f ? 0.25f : N.dyn < 0.72f ? 0.62f : 1.0f; const int lv = N.dyn < 0.38f ? 0 : N.dyn < 0.72f ? 1 : 2;
            playString (I.pluck, I.modes, N.f0, vel, 91u + (uint32_t) i, y); float a[kBandsP], b[kBandsP]; bandsOf (y.data(), (long) y.size(), 0.03f, 0.43f, a); if (long_[i]) bandsOf (y.data(), (long) y.size(), 0.65f, 1.05f, b);
            float mx = -300.0f; for (int j = 0; j < kBandsP; ++j) mx = std::max (mx, early[i][(size_t) j]);
            double ls = 0, lw = 0; for (int j = 0; j < kBandsP; ++j) { const float want = early[i][(size_t) j]; if (want < mx - 40.0f || bandHz (j) < 0.8f * N.f0) continue; const double w = std::pow (10.0, 0.03 * (want - mx)); ls += w * (want - a[j]); lw += w; } const float lev = lw > 0.0 ? (float) (ls / lw) : 0.0f;   // set level by the strong bands
            for (int j = 0; j < kBandsP; ++j)
            {
                const float want = early[i][(size_t) j]; if (want < mx - 48.0f || bandHz (j) < 0.8f * N.f0) continue;
                const float w = want > mx - 30.0f ? 1.0f : 0.5f, e = clampf (want - a[j] - lev, -20.0f, 20.0f); re[j] += w * e; we[j] += w; err += w * std::fabs (e); errW += w;
                if (bandHz (j) > 2600.0f) { top[lv] += w * e; topW[lv] += w; }
                if (long_[i] && late[i][(size_t) j] > N.floorDb - 30.0f)
                {   // how much faster it should have died away, dB a second
                    const float d = clampf (((late[i][(size_t) j] - want) - (b[j] - a[j])) / 0.62f, -60.0f, 60.0f); if (bandHz (j) < 900.0f) { lowRate += w * d; lowW += w; } else if (bandHz (j) > 2300.0f && late[i][(size_t) j] > mx - 70.0f) { hiRate += w * d; hiW += w; }
                }
            }
        }
        const float e = (float) (err / std::max (errW, 1.0e-9)); if (e < bestE) { bestE = e; best = I.pluck; bestF = F; std::copy (I.modes, I.modes + kBodyModes, bestM); }
        if (pass == 6) break;
        const float ease = pass < 3 ? 0.8f : 0.55f;
        // decay first: a rate in dB a second is 60 over the time to -60
        auto slower = [ease] (float t60, double r, double w) { return w < 1.0 ? t60 : clampf (60.0f / clampf (60.0f / t60 - ease * (float) (r / w), 1.6f, 900.0f), t60 * 0.4f, t60 * 2.5f); };
        I.pluck.t60 = clampf (slower (I.pluck.t60, lowRate, lowW), std::max (0.3f, 0.7f * heard), std::min (24.0f, 1.45f * heard)); I.pluck.t60Hf = clampf (slower (I.pluck.t60Hf, hiRate, hiW), std::max (0.03f, 0.5f * heardHf), std::min (I.pluck.t60, 3.0f * heardHf));
        // the edge: what a soft pluck lacks at the top is roundness, what a loud one lacks is a nail
        const float hard = topW[1] + topW[2] > 1.0 ? (float) ((top[1] + top[2]) / (topW[1] + topW[2])) : 0.0f, soft = topW[0] > 1.0 ? (float) (top[0] / topW[0]) : hard;
        I.pluck.hardMs = clampf (I.pluck.hardMs * std::exp2 (-ease * hard / 9.0f), 0.02f, 1.2f); I.pluck.softMs = clampf (I.pluck.softMs * std::exp2 (-ease * soft / 9.0f), std::max (0.06f, I.pluck.hardMs), 2.4f);
        // the rest is the body
        float r[kBandsP]; for (int j = 0; j < kBandsP; ++j) r[j] = we[j] > 0.6 ? (float) (re[j] / we[j]) - (bandHz (j) > 2600.0f ? 0.6f * hard : 0.0f) : 0.0f; float sm[kBandsP]; for (int j = 0; j < kBandsP; ++j) sm[j] = 0.2f * r[std::max (0, j - 1)] + 0.6f * r[j] + 0.2f * r[std::min (kBandsP - 1, j + 1)];
        for (int j = 0; j < Fit::J; ++j) { const float x = clampf (3.0f * std::log2 (Fit::hz (j) / 100.0f), 0.0f, (float) kBandsP - 1.001f); const int q = (int) x; F.c[j] = clampf (F.c[j] + ease * lerpf (sm[q], sm[q + 1], x - (float) q), -60.0f, 40.0f); }
        std::vector<world::Pt> c; for (int j = 0; j < Fit::J; ++j) c.push_back ({ Fit::hz (j), F.c[j] }); own::modesFromCurve (c, I.modes);
    }
    I.pluck = best; F = bestF; std::copy (bestM, bestM + kBodyModes, I.modes); return bestE;
}

struct Vib { float cents = 0.0f, hz = 5.5f, delayMs = 350.0f, amDb = 0.0f, rough = 1.0f, scoop = 0.0f; bool any = false; };
Vib vibrato (const Note& N)
{
    Vib v; const int a = N.s0, b = N.s1, n = b - a; if (n < 60) return v;
    std::vector<float> c ((size_t) n), l ((size_t) n); for (int i = 0; i < n; ++i) { c[(size_t) i] = 1200.0f * std::log2 (N.f[(size_t) (a + i)] / N.f0); l[(size_t) i] = N.env[(size_t) (a + i)]; }
    auto centred = [n] (std::vector<float> x) { std::vector<float> o (x.size()); const int w = 40; for (int i = 0; i < n; ++i) { float s = 0; int m = 0; for (int j = std::max (0, i - w); j <= std::min (n - 1, i + w); ++j) { s += x[(size_t) j]; ++m; } o[(size_t) i] = x[(size_t) i] - s / (float) m; } return o; };
    const auto d = centred (c), e = centred (l);
    double bestP = 0, tot = 1.0e-9; float bh = 5.5f; cf at {}; for (float x : d) tot += (double) x * x; tot /= n;
    for (float hz = 3.0f; hz <= 9.0f; hz += 0.1f)
    {   // in stretches of a second, so that a wandering speed doesn't cancel itself
        double p = 0; int m = 0; const int w = std::min (n, 200); for (int s = 0; s + w <= n; s += w / 2) { cf q {}; for (int i = 0; i < w; ++i) { const float ph = 2.0f * kPiF * hz * 0.005f * (float) (s + i); q += d[(size_t) (s + i)] * cf (std::cos (ph), std::sin (ph)); } q *= 2.0f / (float) w; p += std::norm (q); ++m; }
        p /= std::max (1, m); if (p > bestP) { bestP = p; bh = hz; }
    }
    const float amp = (float) std::sqrt (bestP);
    v.any = amp > 4.0f && 0.5 * bestP > 0.3 * tot;
    // what is left when the vibrato is taken away: unsteadiness (quicker than 80 ms)
    { double s = 0; int m = 0; for (int i = 8; i < n - 8; ++i) { float w = 0; for (int j = -8; j <= 8; ++j) w += c[(size_t) (i + j)]; const float r = c[(size_t) i] - w / 17.0f; s += (double) r * r; ++m; } v.rough = m ? (float) std::sqrt (s / m) : 1.0f; if (v.any) v.rough = std::max (0.4f, v.rough - 0.12f * amp); }
    if (v.any)
    {
        v.cents = amp; v.hz = bh; double sxy = 0, sxx = 0; for (int i = 0; i < n; ++i) { sxy += (double) d[(size_t) i] * e[(size_t) i]; sxx += (double) d[(size_t) i] * d[(size_t) i]; }
        v.amDb = clampf ((float) (sxy / std::max (sxx, 1.0e-9)) * amp * 2.0f, -6.0f, 6.0f);
        // how long before it opens
        const int w = std::max (10, (int) (200.0f / bh)); float full = 0; std::vector<float> dep; for (int s = 0; s + w <= n; s += 6) { double q = 0; for (int i = 0; i < w; ++i) q += (double) d[(size_t) (s + i)] * d[(size_t) (s + i)]; dep.push_back ((float) std::sqrt (2.0 * q / w)); }
        full = percentile (dep, 0.7f); int k = 0; while (k + 1 < (int) dep.size() && dep[(size_t) k] < 0.55f * full) ++k; v.delayMs = 5.0f * (float) (a - N.on / kStep + k * 6 + w / 2);
    }
    // where the note comes from
    { const int o = N.on / kStep + 3; std::vector<float> st; for (int i = o; i < std::min (o + 8, (int) N.f.size()); ++i) st.push_back (1200.0f * std::log2 (N.f[(size_t) i] / N.f0)); v.scoop = st.empty() ? 0.0f : median (st); }
    return v;
}

// distance between the measured noise and one of the colours of Air.h; both as dB in bands a third of an octave wide
float colourDistance (const std::vector<float>& band, const std::vector<float>& wt, int cls, float& offset)
{
    const auto& C = air::colour (cls); std::vector<float> m (band.size());
    for (size_t i = 0; i < band.size(); ++i)
    {
        const float f = 125.0f * std::exp2 ((float) i / 3.0f); auto sec = [f] (float fc, float q, int kind, float db) { const float x = f / fc, x2 = x * x, re = 1 - x2; if (kind == 0) { const float im = x / q; return x2 * x2 / (re * re + im * im); } if (kind == 1) { const float im = x / q; return 1 / (re * re + im * im); } const float A = std::pow (10.0f, db / 40), n = x * A / q, d = x / (A * q); return (re * re + n * n) / (re * re + d * d); };
        const float lo = sec (C.lp, 0.6f, 1, 0); m[i] = dbOf (sec (C.hp, 0.7f, 0, 0) * lo * lo * sec (C.b1, C.q1, 2, C.d1) * sec (C.b2, C.q2, 2, C.d2) * f);
    }
    double tot = 0; for (float x : m) tot += std::pow (10.0, x / 10.0); for (float& x : m) x -= dbOf (tot);
    double s = 0, w = 0; for (size_t i = 0; i < m.size(); ++i) { s += wt[i] * (band[i] - m[i]); w += wt[i]; } offset = (float) (s / std::max (w, 1.0e-9));
    double e = 0; for (size_t i = 0; i < m.size(); ++i) { const float d = clampf (band[i] - m[i] - offset, -20, 20); e += wt[i] * d * d; } return (float) std::sqrt (e / std::max (w, 1.0e-9));
}

std::vector<world::Pt> points (const Fit& F) { std::vector<world::Pt> c; for (int j = 0; j < Fit::J; ++j) c.push_back ({ Fit::hz (j), F.c[j] }); return c; }
} // namespace

Result learn (const std::vector<Clip>& clips, int as, std::atomic<float>* progress, const std::atomic<bool>* cancel)
{
    Result R; auto fail = [&R] (const char* why) { R.ok = false; R.error = why; return R; };
    auto tell = [progress] (float x) { if (progress != nullptr) progress->store (x); }; auto stop = [cancel] { return cancel != nullptr && cancel->load(); };
    std::vector<Note> all;
    for (size_t i = 0; i < clips.size() && all.size() < 96; ++i)
    {
        if (stop()) return fail ("stopped");
        std::vector<float> x = clips[i].x; for (float& v : x) if (! std::isfinite (v)) v = 0.0f;
        if (std::fabs (clips[i].sr - kSr) > 1.0 && clips[i].sr > 4000.0)
        { const double r = clips[i].sr / kSr; const Sinc s ((float) std::min (0.97, 0.97 / r)); std::vector<float> y ((size_t) ((double) x.size() / r)); for (size_t k = 0; k < y.size(); ++k) y[k] = s.at (x.data(), (long) x.size(), (double) k * r); x.swap (y); }
        if (x.size() > (size_t) (90.0 * kSr)) x.resize ((size_t) (90.0 * kSr));
        segment (std::move (x), clips[i].level, all); tell (0.15f * (float) (i + 1) / (float) clips.size());
    }
    if (all.empty()) return fail ("No notes in there: the recording is silent or too short.");
    std::vector<Note*> use; int done = 0, voted = 0;
    for (auto& N : all) { if (stop()) return fail ("stopped"); if (findPitch (N)) { shape (N); use.push_back (&N); } tell (0.15f + 0.45f * (float) ++done / (float) all.size()); }
    if (use.size() > 60) { std::sort (use.begin(), use.end(), [] (Note* a, Note* b) { return a->f0 < b->f0; }); std::vector<Note*> some; for (int i = 0; i < 60; ++i) some.push_back (use[(size_t) i * use.size() / 60]); use.swap (some); }
    if (use.empty()) return fail ("No steady pitch in there. Single notes work best, one at a time.");
    int long_ = 0; for (auto* N : use) if (N->env.size() > 90) { ++long_; voted += N->plucked ? 1 : 0; }
    const bool plucked = as == A_PLUCKED || (as == A_GUESS && 2 * voted > std::max (1, long_));
    for (auto* N : use) if (N->plucked != plucked) { N->plucked = plucked; if (plucked) { N->s0 = N->on / kStep + 6; N->s1 = std::min ((int) N->env.size() - 4, N->s0 + 60); } else { N->s0 = std::min ((int) N->env.size() - 14, N->on / kStep + 24); N->s1 = (int) N->env.size() - 6; } }
    done = 0; for (auto* N : use) { if (stop()) return fail ("stopped"); harmonics (*N); tell (0.6f + 0.3f * (float) ++done / (float) use.size()); }
    use.erase (std::remove_if (use.begin(), use.end(), [] (Note* N) { return N->K < 1; }), use.end());
    if (use.empty()) return fail ("The notes are too short to measure. Half a second or more works best.");
    R.notes = (int) use.size(); R.guessed = as == A_GUESS;
    std::vector<float> midi; for (auto* N : use) midi.push_back (69.0f + 12.0f * std::log2 (N->f0 / 440.0f));
    R.lowest = *std::min_element (midi.begin(), midi.end()); R.highest = *std::max_element (midi.begin(), midi.end());
    std::vector<float> atk; for (auto* N : use) atk.push_back (N->attackMs); R.attackMs = median (atk);
    loudness (use); for (auto* N : use) ++(N->dyn < 0.38f ? R.soft : N->dyn < 0.72f ? R.medium : R.loud);
    auto& I = R.inst; auto& D = I.def; I.plucked = plucked; D.name = "taught"; D.top = 127; D.ringing = 0.0f; D.spread = 1.0f;

    if (! plucked)
    {
        auto level = [] (const Note& N, int k, float& w) { const float h = N.h[(size_t) k - 1], q = N.nz[(size_t) k - 1]; w = h > 2.0f * q && h > 0.0f ? 1.0f : h > 0.5f * q ? 0.25f : 0.0f; w /= 1.0f + 0.04f * (float) k; return dbOf (h); };
        const Fit F = fitBody (use, level, use.size() > 4 ? 1.2f : 3.0f);
        D.curve = points (F); D.tilt = -6.0f; D.even = clampf (F.even, -14.0f, 6.0f); D.h1 = clampf (F.h1, -10.0f, 12.0f); D.ripple = clampf (F.resid * 1.15f, 1.0f, 7.5f); R.ripple = F.resid;
        // noise: its bands against all of the tone
        const int B = 21; std::vector<float> bandDb ((size_t) B), wt ((size_t) B, 0.0f); { std::vector<std::vector<float>> per ((size_t) B); std::vector<float> tot;
            for (auto* N : use)
            {
                double tone = 0; for (float h : N->h) tone += h; const double fl = std::pow (10.0, N->floorDb / 10.0); std::vector<double> b ((size_t) B, 0.0); std::vector<bool> got ((size_t) B, false); double sum = 0;
                for (int k = 0; k < N->K; ++k) { const float f = N->f0 * (float) (k + 1); const int j = (int) std::lround (3.0f * std::log2 (f / 125.0f)); if (j < 0 || j >= B) continue;
                    // density times the width of the band
                    b[(size_t) j] += N->nz[(size_t) k] / N->f0; got[(size_t) j] = true; per[(size_t) j].push_back (0.0f); per[(size_t) j].pop_back(); }
                std::vector<int> c ((size_t) B, 0); for (int k = 0; k < N->K; ++k) { const int j = (int) std::lround (3.0f * std::log2 (N->f0 * (float) (k + 1) / 125.0f)); if (j >= 0 && j < B) ++c[(size_t) j]; }
                for (int j = 0; j < B; ++j) if (got[(size_t) j]) { const double f = 125.0 * std::exp2 (j / 3.0), v = b[(size_t) j] / c[(size_t) j] * f * 0.2316; sum += v; per[(size_t) j].push_back (dbOf (v / std::max (tone, 1.0e-20))); }
                sum = std::max (sum - 0.5 * fl, 0.25 * sum); tot.push_back (dbOf (sum / std::max (tone, 1.0e-20)));
            }
            for (int j = 0; j < B; ++j) if (! per[(size_t) j].empty()) { bandDb[(size_t) j] = median (per[(size_t) j]); wt[(size_t) j] = std::min (1.0f, 0.4f + 0.2f * (float) per[(size_t) j].size()); }
            R.airDb = percentile (tot, 0.4f); }
        // habits
        std::vector<float> vc, vh, vd, va, ro, sc; int moving = 0; for (auto* N : use) { const Vib v = vibrato (*N); if (N->s1 - N->s0 >= 60) { ro.push_back (v.rough); sc.push_back (v.scoop); vc.push_back (v.any ? v.cents : 0.0f); if (v.any) { ++moving; vh.push_back (v.hz); vd.push_back (v.delayMs); va.push_back (v.amDb); } } }
        const float depth = vc.empty() ? 0.0f : percentile (vc, 0.6f); R.vibCents = depth; R.vibHz = vh.empty() ? 5.4f : median (vh);
        D.vibCents = clampf (vc.empty() ? 12.0f : std::max (2.0f, depth * 2.0f), 0.0f, 200.0f); D.vibHz = clampf (R.vibHz - 0.3f, 3.5f, 8.0f); D.vibAm = va.empty() ? 0.5f : clampf (median (va), -4.0f, 4.5f); D.vibDelay = vd.empty() ? 1.2f : clampf (median (vd) / 450.0f, 0.5f, 2.2f);
        { float s = 0; for (float x : vc) s += (x - depth) * (x - depth); D.vibVar = vc.size() < 3 || depth < 4 ? 0.4f : clampf (std::sqrt (s / (float) vc.size()) / depth, 0.2f, 0.7f); }
        D.rough = clampf (ro.empty() ? 1.5f : median (ro) * 1.1f, 0.5f, 6.0f); D.attack = clampf (R.attackMs / 95.0f, 0.3f, 2.2f); D.glide = 1.0f; const float from = sc.empty() ? 0.0f : median (sc); D.scoop = from < -22.0f ? clampf (-from / 130.0f, 0.15f, 0.8f) : 0.12f; D.breaths = 1.0f;
        // what is it? Harmonics that die at once: a flute. No unsteadiness and hardly any noise: a free reed.
        double p1 = 0, pr = 0, hiP = 0; for (auto* N : use) { double t = 0, u = 0, v = 0; for (int k = 0; k < N->K; ++k) { t += N->h[(size_t) k]; if (k >= 3) u += N->h[(size_t) k]; if (k == 0) v = N->h[0]; } p1 += v / t; pr += u / t; hiP += 1; } p1 /= hiP; pr /= hiP;
        // a bow takes its time, scratches, wavers, and leaves the fundamental weak
        const float bowed = (R.airDb + 37.0f) / 3.0f + (D.rough - 1.2f) / 0.4f + (R.attackMs - 100.0f) / 30.0f + (F.h1 < -3.0f ? 1.0f : F.h1 > 3.0f ? -2.0f : 0.0f);
        int kind = world::K_REED;
        if (as == A_BOWED) kind = world::K_BOWED; else if (as == A_SUNG) kind = world::K_VOICE; else if (as == A_GUESS && bowed > 2.6f) kind = world::K_BOWED; else kind = pr < 0.02 || (pr < 0.06 && p1 > 0.55) ? world::K_FLUTE : world::K_REED;
        D.kind = kind; D.family = kind == world::K_BOWED ? STRINGS : WINDS; D.orn = kind == world::K_BOWED ? world::O_NORDIC : kind == world::K_VOICE ? world::O_VOICE : kind == world::K_FLUTE ? world::O_FLUTE : world::O_REED;
        if (depth > 25.0f && kind == world::K_BOWED) D.orn = world::O_HUQIN;
        D.beta = kind == world::K_BOWED ? 0.0f : 0.0f;   // the bow point is in the curve already
        static const std::vector<int> cls[4] = { { air::VIOLIN, air::VIOLA, air::CELLO, air::BASS, air::HUQIN, air::GAMBA }, { air::FLUTE, air::PIPE, air::WOODS }, { air::REED, air::WOODS, air::TRUMPET, air::HORN, air::TROMBONE, air::FREEREED }, { air::VOICE } };
        const auto& L = cls[kind == world::K_BOWED ? 0 : kind == world::K_FLUTE ? 1 : kind == world::K_VOICE ? 3 : 2]; float bd = 1.0e9f; for (int c : L) { float off = 0; const float d = colourDistance (bandDb, wt, c, off); if (d < bd) { bd = d; D.airClass = c; } }
        const auto& C = air::colour (D.airClass); D.airDb = clampf (R.airDb - 0.5f * (C.soft + C.loud), -10.0f, 14.0f); D.airSize = 1.0f;
        // louder is brighter: by how much, if the recording has both loud and soft notes
        std::vector<float> lv; for (auto* N : use) { double t = 0; for (float h : N->h) t += h; lv.push_back (dbOf (t)); } R.range = percentile (lv, 0.9f) - percentile (lv, 0.1f);
        static const std::vector<world::Pt> bow { { 100, 0 }, { 500, 0 }, { 1200, 3 }, { 2500, 7 }, { 5000, 10 } }, reed { { 600, 0 }, { 1500, 3 }, { 3000, 7 }, { 6000, 10 } }, flute { { 500, 0 }, { 1200, 5 }, { 3000, 8 } }, voice { { 400, 0 }, { 1200, 2 }, { 2800, 7 }, { 5000, 8 } };
        D.loud = kind == world::K_BOWED ? bow : kind == world::K_FLUTE ? flute : kind == world::K_VOICE ? voice : reed; D.soft = kind == world::K_FLUTE ? 3.6f : 3.0f;
        if (R.range > 9.0f && use.size() >= 5)
        {   // per band: how much its share grows for every decibel of level, with the part that comes from pitch taken out
            static const float edge[6] = { 350, 900, 1800, 3500, 7000, 14000 }; std::vector<world::Pt> g; std::vector<double> much;
            for (int b = 0; b < 6; ++b)
            {
                const float f1 = b ? edge[b - 1] : 60.0f, f2 = edge[b]; double sx = 0, sy = 0, sxx = 0, sxy = 0, m = 0;
                for (size_t q = 0; q < use.size(); ++q) for (int k = 1; k <= use[q]->K; ++k) { const float f = use[q]->f0 * (float) k; float w = 1; const float l = level (*use[q], k, w); if (f < f1 || f >= f2 || w < 0.05f) continue;
                    const float x = std::log2 (f / 55.0f) * 4.0f; const int j = std::clamp ((int) x, 0, Fit::J - 2); const float want = F.c[j] + (x - (float) j) * (F.c[j + 1] - F.c[j]) - 6.0f * std::log2 ((float) k); const float e = l - want - lv[q]; sx += w * lv[q]; sy += w * e; sxx += w * lv[q] * lv[q]; sxy += w * lv[q] * e; m += w; }
                const double v = m * sxx - sx * sx; const float s = v > 1.0 ? (float) ((m * sxy - sx * sy) / v) : 0.0f; g.push_back ({ std::sqrt (f1 * f2), clampf (s * 22.0f, -6.0f, 26.0f) }); much.push_back (m);
            }
            // relative to the lower middle; where little was heard, and once it stops growing, it stays where it was
            const float base = much[1] > 8.0 ? g[1].db : 0.0f; float grown = 0.0f; for (size_t i = 0; i < g.size(); ++i) { const float v = i < 2 || much[i] < 12.0 ? 0.0f : std::max (0.0f, g[i].db - base); grown = std::max (grown, v); g[i].db = grown; }
            if (g.back().db > 4.0f) { D.loud = g; D.soft = 1.0f; }
        }
        // height and loudness, the beginnings, the restlessness
        const float mid = 0.5f * (R.lowest + R.highest);
        const auto& kin = players::model (kind == world::K_BOWED ? (mid >= 69.0f ? players::VIOLIN : mid >= 58.0f ? players::VIOLA : mid >= 45.0f ? players::CELLO : players::DBASS) : kind == world::K_FLUTE ? players::FLUTE : players::OBOE);
        R.ripple = fitGrid (use, level, F, D, I.model.grid); I.grid = true; D.ripple = clampf (R.ripple * 1.15f, 1.0f, 7.5f);
        I.body.resize ((size_t) players::kBins + 2); for (int b = 0; b < players::kBins + 2; ++b) I.body[(size_t) b] = world::Tables::at (D.curve, 20.0f * std::exp2 ((float) b / players::kBinsPerOct));
        I.starts = beginnings (use, kin, I.model);
        if (I.starts)
        {
            if (kind == world::K_VOICE) I.model.slur = { { { 2.0f, 2.0f }, { 3.0f, 3.0f } }, 1.0f, 30, 40, 50, { 55, 70 } };   // singers glide
            D.attack = kind == world::K_FLUTE || kind == world::K_REED ? 0.6f : 1.0f;   // (the time is in the beginnings now)
        }
        if (F.hi < 5000.0f) R.remarks.push_back ("There is little above " + std::to_string ((int) (F.hi / 100.0f) * 100) + " Hz to measure; a brighter recording says more about the body.");
    }
    else
    {
        // plucked: the spectrum just after the pluck, and how long each harmonic lasts
        auto lineOf = [] (const Note& N, int k, float t0, float t1, float& at0, float& slope, int& m)
        {
            double sx = 0, sy = 0, sxx = 0, sxy = 0; m = 0; float top = -200.0f; for (const auto& r : N.ht) top = std::max (top, r[(size_t) k - 1]);
            const float base = 0.5f * 16.0f / N.f0;   // middle of the first window
            for (size_t i = 0; i < N.ht.size(); ++i) { const float t = base + N.hop * (float) i - (float) N.on / (float) kSr, y = N.ht[i][(size_t) k - 1]; if (t < t0 || t > t1 || y < top - 42.0f || y < -105.0f) continue; sx += t; sy += y; sxx += t * t; sxy += t * y; ++m; }
            if (m < 5) return false; const double v = m * sxx - sx * sx; slope = (float) ((m * sxy - sx * sy) / std::max (v, 1.0e-9)); at0 = (float) ((sy - slope * sx) / m); return true;
        };
        std::vector<float> lt, lx, hf, early, late, lvl2; 
        for (auto* N : use) for (int k = 1; k <= std::min (N->K, 60); ++k)
        {
            float a = 0, s = 0; int m = 0; if (! lineOf (*N, k, 0.05f, 4.0f, a, s, m) || s > -1.0f) continue; const float t60 = clampf (-60.0f / s, 0.02f, 40.0f), f = N->f0 * (float) k;
            if (k <= 3) { lt.push_back (std::log2 (t60)); lx.push_back (std::log2 (N->f0 / 220.0f)); } if (f > 2800.0f && f < 5600.0f) hf.push_back (std::log2 (t60));
            float a1 = 0, s1 = 0, a2 = 0, s2 = 0; if (k <= 5 && lineOf (*N, k, 0.03f, 0.35f, a1, s1, m) && lineOf (*N, k, 0.8f, 5.0f, a2, s2, m) && s2 < -1.0f && s1 < s2) { early.push_back (s1 / s2); lvl2.push_back (a2 - a1); }
        }
        auto& Q = I.pluck; Q = pluck::def (world::LUTE);
        if (lt.empty()) return fail ("The notes stop too soon to hear how the string rings. Let each one fade out by itself.");
        {   // the middle of all slopes between two notes, so that a few bad ones don't pull it away
          std::vector<float> g; for (size_t i = 0; i < lt.size(); ++i) for (size_t j = i + 1; j < lt.size(); ++j) if (std::fabs (lx[j] - lx[i]) > 0.35f) g.push_back ((lt[j] - lt[i]) / (lx[j] - lx[i]));
          const float s = g.size() > 8 ? clampf (median (g), -1.2f, 0.1f) : -0.5f; std::vector<float> c; for (size_t i = 0; i < lt.size(); ++i) c.push_back (lt[i] - s * lx[i]); Q.t60Pitch = -s; Q.t60 = clampf (std::exp2 (median (c)), 0.3f, 18.0f); }
        Q.t60Hf = hf.empty() ? Q.t60 * 0.25f : clampf (std::exp2 (median (hf)), 0.05f, Q.t60); R.decayS = Q.t60;
        Q.bloom = early.empty() ? 1.8f : clampf (median (early), 1.0f, 4.5f); Q.second = lvl2.empty() ? 0.4f : clampf (std::pow (10.0f, median (lvl2) / 20.0f), 0.1f, 0.75f); Q.ring = Q.t60 > 4.0f ? 0.9f : 0.3f;
        // the pluck itself: levels run back to the start
        auto level = [&] (const Note& N, int k, float& w) { float a = 0, s = 0; int m = 0; if (! lineOf (N, k, 0.02f, 0.5f, a, s, m) || a < -110.0f) { w = 0; return 0.0f; } w = 1.0f / (1.0f + 0.05f * (float) k); return a; };
        // where it was plucked: harmonics with a node there are missing
        float bestE = 1.0e9f; Fit F; for (float beta = 0.05f; beta <= 0.5f; beta += 0.015f)
        { auto lv = [&] (const Note& N, int k, float& w) { const float a = level (N, k, w); const float s = std::max (0.06f, std::fabs (std::sin (kPiF * (float) k * beta))); return a - 20.0f * std::log10 (s) ; }; const Fit G = fitBody (use, lv, 2.0f); if (G.resid < bestE) { bestE = G.resid; F = G; Q.beta = beta; } if (stop()) return fail ("stopped"); }
        { auto lv = [&] (const Note& N, int k, float& w) { return level (N, k, w) - 20.0f * std::log10 (std::max (0.3f, std::fabs (std::sin (kPiF * (float) k * 0.16f)))); }; const Fit G = fitBody (use, lv, 2.0f); if (G.resid < bestE + 0.5f) { F = G; Q.beta = 0.16f; bestE = G.resid; } }   // no clear place: somewhere usual
        R.ripple = bestE;
        // the edge of the pluck: how far up the curve keeps up with 1/k
        { int j = 12; while (j + 1 < Fit::J && F.c[j] > -13.0f) ++j; const float edge = Fit::hz (j); Q.hardMs = clampf (320.0f / edge, 0.03f, 0.9f); Q.softMs = clampf (3.0f * Q.hardMs, 0.12f, 1.6f); for (int i = 0; i < Fit::J; ++i) { const float over = std::log2 (Fit::hz (i) / edge); if (over > 0.0f) F.c[i] += 8.0f * over; } }
        // stiffness: how far the harmonics are stretched
        { std::vector<float> bs; for (auto* N : use) { const int n = 1 << 15; if ((long) N->x.size() < N->on + n + 1500) continue; std::vector<cf> a ((size_t) n); for (int i = 0; i < n; ++i) a[(size_t) i] = N->x[(size_t) (N->on + 1500 + i)] * (0.5f - 0.5f * std::cos (2.0f * kPiF * (float) i / (float) n)); fft (a); const double bin = kSr / n;
              double sxx = 0, sxy = 0, sx = 0, sy = 0, m = 0; for (int k = 1; k <= 24; ++k) { const double c = N->f0 * k * std::sqrt (1.0 + 4.0e-5 * k * k) / bin; const int r = std::max (2, (int) (0.25 * N->f0 / bin)); int pk = (int) c; double pv = 0, av = 0; int an = 0; for (int b = std::max (1, (int) c - r); b <= (int) c + r && b < n / 2 - 1; ++b) { const double p = std::norm (a[(size_t) b]); av += p; ++an; if (p > pv) { pv = p; pk = b; } } if (pv < 25.0 * av / std::max (1, an) || pk < 1) continue;
                  const double l0 = std::log (std::norm (a[(size_t) pk - 1]) + 1e-30), l1 = std::log (pv + 1e-30), l2 = std::log (std::norm (a[(size_t) pk + 1]) + 1e-30), f = (pk + 0.5 * (l0 - l2) / (l0 - 2 * l1 + l2)) * bin / k, y = f * f, x = (double) k * k; sx += x; sy += y; sxx += x * x; sxy += x * y; m += 1; }
              if (m >= 6) { const double v = m * sxx - sx * sx, g = (m * sxy - sx * sy) / v, c = (sy - g * sx) / m; bs.push_back ((float) std::max (0.0, g / c) / std::exp2 (0.9f * std::log2 (N->f0 / 220.0f))); } }
          Q.stiff = bs.empty() ? 6.0e-5f : clampf (median (bs), 5.0e-6f, 6.0e-4f); }
        Q.nail = clampf (0.35f * std::exp2 ((F.c[26] + 10.0f) / 14.0f), 0.04f, 0.6f); Q.moveCents = 0.8f; Q.level = 0.0f; Q.jaw = 0.0f; Q.softPitch = 0.0f; Q.rollHz = 11.0f;
        own::modesFromCurve (points (F), I.modes); tell (0.92f);
        R.ripple = refine (use, F, I, stop); if (stop()) return fail ("stopped");
        R.decayS = Q.t60; Q.ring = Q.t60 > 4.0f ? 0.9f : 0.3f; D.curve = points (F); D.kind = world::K_PLUCKED; D.family = STRINGS; D.orn = world::O_PLUCK; D.tilt = -6.0f; D.soft = 3.0f; D.vibCents = 12.0f; D.vibHz = 5.3f; D.vibVar = 0.5f; D.vibDelay = 1.2f; D.attack = 1.0f; D.glide = 1.0f; D.scoop = 0.1f; D.breaths = 0.0f; D.ripple = clampf (F.resid, 0.0f, 6.0f); D.airClass = air::VIOLIN; D.airSize = 1.0f;
        { const Vib v = vibrato (*use[0]); if (v.any) { D.vibCents = clampf (v.cents * 2.0f, 2.0f, 120.0f); D.vibHz = v.hz; R.vibCents = v.cents; R.vibHz = v.hz; } }
    }
    for (auto* N : use)
    {   // for listening to what it heard beside what it made of it
        Result::Heard h; h.midi = 69.0f + 12.0f * std::log2 (N->f0 / 440.0f); h.dyn = N->dyn; const size_t from = (size_t) std::max (0, N->on - 960), n = std::min ((size_t) (2.0 * kSr), N->x.size() > from ? N->x.size() - from : 0);
        h.x.assign (N->x.begin() + (long) from, N->x.begin() + (long) (from + n)); double e = 0; for (float v : h.x) e += (double) v * v; const float g = 0.1f / std::max (1.0e-5f, (float) std::sqrt (e / (double) std::max ((size_t) 1, n)));
        float top = 0.0f; for (float& v : h.x) { v *= g; top = std::max (top, std::fabs (v)); } if (top > 0.9f) for (float& v : h.x) v *= 0.9f / top;
        for (size_t i = 0; i < 480 && i < n; ++i) { h.x[i] *= (float) i / 480.0f; h.x[n - 1 - i] *= (float) i / 480.0f; }
        R.heard.push_back (std::move (h));
    }
    std::sort (R.heard.begin(), R.heard.end(), [] (const Result::Heard& a, const Result::Heard& b) { return a.midi < b.midi; });
    if (use.size() < 4) R.remarks.push_back ("Four or more notes, spread from low to high, separate the string from the body better.");
    else if (R.highest - R.lowest < 9.0f) R.remarks.push_back ("The notes are close together. A wider range says more about the body.");
    tell (0.97f); R.ok = true; tell (1.0f); return R;
}
} // namespace sk::learn
