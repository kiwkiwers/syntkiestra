// syntkiestra: the room around the orchestra.
//
// Direct sound and early reflections come from a shoebox image-source model (Allen & Berkley 1979)
// computed for every section's seat on the stage and for where you sit, heard through a
// near-coincident pair of cardioid microphones (ORTF: 17 cm, +/-55 degrees). Each path gets its
// own delay, 1/r spreading loss, wall absorption and microphone pattern. When the geometry
// changes the new tap set is crossfaded in, so moving a section never clicks or zips.
// Late reverberation is CloudSeed (see Reverb.h).
#pragma once
#include "Dsp.h"
#include "Arranger.h"

namespace sk
{
struct RoomGeo { float W, L, H, absorb, stageR, stageY, airHz; };
constexpr RoomGeo kRooms[3] = {
    { 10.0f, 14.0f, 4.5f, 0.42f, 5.0f, 6.0f, 9500.0f },     // studio
    { 28.0f, 45.0f, 16.0f, 0.22f, 11.0f, 14.0f, 7000.0f },  // hall
    { 34.0f, 90.0f, 32.0f, 0.12f, 12.0f, 16.0f, 5200.0f },  // cathedral
};

struct StageLayout
{
    float pan[kNumSections] { -0.92f, -0.37f, 0.34f, 0.92f, 0.95f, -0.03f, -0.5f, 0.12f, 0.62f, -0.30f };
    float depth[kNumSections] { 0.37f, 0.37f, 0.37f, 0.37f, 0.74f, 0.68f, 0.86f, 0.93f, 0.9f, 0.13f };
    uint8_t mute[kNumSections] {};
    uint8_t solo[kNumSections] {};
    float listenerX = 0.0f, listenerY = 1.0f;   // direction from the podium, normalised
};

class Stage
{
public:
    static constexpr int kTaps = 18;
    static constexpr int kErLen = 1 << 16;
    static constexpr int kDirLen = 1 << 14;
    static constexpr int kFade = 2048;

    struct Geometry { int room = 1; float distance = 8.0f; StageLayout layout; };

    void prepare (float sampleRate)
    {
        sr = sampleRate;
        for (int s = 0; s < kNumSections; ++s)
        {
            er[s].prepare (kErLen);
            dirL[s].prepare (kDirLen);
            dirR[s].prepare (kDirLen);
        }
        bleedBufL.prepare (4096); bleedBufR.prepare (4096);
        bleedLp[0].setCutoff (3800.0f, sr); bleedLp[1].setCutoff (3800.0f, sr);
        haveGeo = false; fadePos = kFade;
        reset();
    }
    void reset()
    {
        for (int s = 0; s < kNumSections; ++s)
        {
            er[s].clear(); dirL[s].clear(); dirR[s].clear();
            airL[s].reset(); airR[s].reset();
        }
        bleedBufL.clear(); bleedBufR.clear(); bleedLp[0].reset(); bleedLp[1].reset();
        for (int s = 0; s < kNumSections; ++s) { erAirL[s].reset(); erAirR[s].reset(); quietCount[s] = 0; dDel[s] = dDelT[s]; dGain[s] = dGainT[s]; }
        if (havePending) { compute (pendingGeo, sets[cur]); applyDirect (pendingGeo, true); currentGeo = pendingGeo; havePending = false; }
        fadePos = kFade;
    }

    // Call once per block (cheap when nothing changed).
    void setGeometry (const Geometry& g)
    {
        if (haveGeo && sameGeo (g, pendingGeo)) return;
        pendingGeo = g; havePending = true;
        if (! haveGeo) { compute (g, sets[cur]); applyDirect (g, true); haveGeo = true; havePending = false; currentGeo = g; }
    }
    float directGain (int s) const { return dGainT[s]; }
    float azimuthPan (int s) const { return panT[s]; }

    // sec*: per-section stereo buses (n samples), processed in place: each becomes that section's
    // direct sound plus its early reflections, as heard from where you sit. The bleed between
    // sections goes to bleedL/bleedR. erLevel scales the reflections (0 = dry); a section with
    // erApart set keeps only its direct sound and its reflections go to erOutL/erOutR instead
    // (dry stems with the room on the main output).
    void process (float* const* secL, float* const* secR, const bool* secActive,
                  float* bleedL, float* bleedR, int n, float erLevel, float bleed,
                  const bool* erApart, float* erOutL, float* erOutR)
    {
        if (havePending && fadePos >= kFade)
        {
            compute (pendingGeo, sets[1 - cur]);
            cur = 1 - cur; fadePos = 0;
            applyDirect (pendingGeo, false);
            currentGeo = pendingGeo; havePending = false;
        }
        const TapSet& A = sets[cur];
        const TapSet& B = sets[1 - cur];
        const float airA = kRooms[currentGeo.room].airHz;
        for (int s = 0; s < kNumSections; ++s) { erAirL[s].setCutoff (airA, sr); erAirR[s].setCutoff (airA, sr); }
        const float bleedGain = bleed * 0.22f;
        const int bd1 = (int) (0.0090f * sr), bd2 = (int) (0.0135f * sr);

        // section by section; the reflections of a whole block at once, four samples at a time
        constexpr int kMost = 64; alignas (16) float bl[kMost] {}, oL[kMost] {}, oR[kMost] {}, wA[kMost], wB[kMost], el[kMost + 4], eR[kMost + 4];
        n = std::min (n, kMost);
        const bool fading = fadePos < kFade;
        if (fading) for (int i = 0; i < n; ++i) { const float f = fadePos + i < kFade ? (float) (fadePos + i) / (float) kFade : 1.0f; wA[i] = std::sin (0.5f * kPi * f); wB[i] = f < 1.0f ? std::cos (0.5f * kPi * f) : 0.0f; }
        for (int s = 0; s < kNumSections; ++s)
        {
            float* const sl = secL[s]; float* const sr_ = secR[s];
            const bool silent = ! secActive[s] && quietCount[s] > kErLen;
            for (int i = 0; i < n; ++i)
            {
                // smoothed direct delay, gain and air absorption
                dDel[s] += (dDelT[s] - dDel[s]) * smoothK;
                dGain[s] += (dGainT[s] - dGain[s]) * smoothK;
                const float xl = sl[i], xr = sr_[i];
                dirL[s].push (xl); dirR[s].push (xr);
                const float m = 0.5f * (xl + xr);
                er[s].push (m);
                if (silent) { sl[i] = sr_[i] = 0.0f; continue; }
                const float dg = dGain[s] * kDirect[s];
                sl[i] = airL[s].process (hermite (dirL[s], dDel[s]) * dg);
                sr_[i] = airR[s].process (hermite (dirR[s], dDel[s]) * dg);
                bl[i] += m * dGain[s];
            }
            if (silent || erLevel <= 0.0f) continue;
            for (int i = 0; i < n; ++i) el[i] = eR[i] = 0.0f;
            taps (er[s], A.t[s], fading ? wA : nullptr, n, el, eR);
            if (fading) taps (er[s], B.t[s], wB, n, el, eR);
            const float eg = erLevel * kEr[s]; const bool apart = erApart != nullptr && erApart[s];
            for (int i = 0; i < n; ++i)
            {   // reflections ride with the section, or go to the room bus (dry stems, wet return)
                const float a = erAirL[s].process (el[i]) * eg, b = erAirR[s].process (eR[i]) * eg;
                if (apart) { oL[i] += a; oR[i] += b; } else { sl[i] += a; sr_[i] += b; }
            }
        }
        for (int i = 0; i < n; ++i)
        {
            bleedBufL.push (bl[i]); bleedBufR.push (bl[i]);
            bleedL[i] = bleedLp[0].process (bleedBufL.read (bd1)) * bleedGain;
            bleedR[i] = bleedLp[1].process (bleedBufR.read (bd2)) * bleedGain;
            erOutL[i] = oL[i]; erOutR[i] = oR[i];
        }
        fadePos = std::min (kFade, fadePos + n);
        for (int s = 0; s < kNumSections; ++s) quietCount[s] = secActive[s] ? 0 : quietCount[s] + n;
    }

private:
    struct SecTaps { int d[kTaps]; float gl[kTaps], gr[kTaps]; };
    // adds the reflections of the last n samples, each tap a straight run through the delay line
    template <typename Line> static void taps (const Line& line, const SecTaps& t, const float* w, int n, float* L, float* R)
    {
        const float* const b = line.buf.data(); const int size = line.mask + 1;
        for (int k = 0; k < kTaps; ++k)
        {
            const int from = (line.w - n - t.d[k]) & line.mask; const float gl = t.gl[k], gr = t.gr[k];
            if (from + n > size || w != nullptr) { for (int i = 0; i < n; ++i) { const float x = b[(size_t) ((from + i) & line.mask)] * (w != nullptr ? w[i] : 1.0f); L[i] += x * gl; R[i] += x * gr; } continue; }
            const float* const x = b + from; int i = 0;
           #if SK_SIMD_SSE
            const __m128 l4 = _mm_set1_ps (gl), r4 = _mm_set1_ps (gr);
            for (; i + 4 <= n; i += 4) { const __m128 v = _mm_loadu_ps (x + i); _mm_store_ps (L + i, _mm_add_ps (_mm_load_ps (L + i), _mm_mul_ps (v, l4))); _mm_store_ps (R + i, _mm_add_ps (_mm_load_ps (R + i), _mm_mul_ps (v, r4))); }
           #endif
            for (; i < n; ++i) { L[i] += x[i] * gl; R[i] += x[i] * gr; }
        }
    }
    struct TapSet { SecTaps t[kNumSections]; };
    // horns face their bells away from the audience: less direct sound, more room. Trumpets point at you.
    static constexpr float kDirect[kNumSections] = { 1, 1, 1, 1, 1, 1, 0.62f, 1.08f, 0.95f, 1.1f };
    static constexpr float kEr[kNumSections]     = { 1, 1, 1, 1, 1, 1, 1.45f, 0.95f, 1.05f, 0.85f };
    TapSet sets[2];
    int cur = 0, fadePos = kFade;
    bool haveGeo = false, havePending = false;
    Geometry pendingGeo, currentGeo;
    float sr = 48000.0f;
    DelayBuf er[kNumSections], dirL[kNumSections], dirR[kNumSections], bleedBufL, bleedBufR;
    OnePoleLP airL[kNumSections], airR[kNumSections], erAirL[kNumSections], erAirR[kNumSections], bleedLp[2];
    float dDel[kNumSections] {}, dDelT[kNumSections] {}, dGain[kNumSections] { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 }, dGainT[kNumSections] { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 }, panT[kNumSections] {};
    int quietCount[kNumSections] {};
    float smoothK = 0.001f;

    static bool sameGeo (const Geometry& a, const Geometry& b)
    {
        if (a.room != b.room || std::fabs (a.distance - b.distance) > 0.02f) return false;
        for (int s = 0; s < kNumSections; ++s)
            if (std::fabs (a.layout.pan[s] - b.layout.pan[s]) > 0.003f || std::fabs (a.layout.depth[s] - b.layout.depth[s]) > 0.003f) return false;
        return std::fabs (a.layout.listenerX - b.layout.listenerX) < 0.003f && std::fabs (a.layout.listenerY - b.layout.listenerY) < 0.003f;
    }

    static float hermite (const DelayBuf& d, float delay)
    {
        const int i = (int) delay; const float f = delay - (float) i;
        const float xm1 = d.read (std::max (i - 1, 0)), x0 = d.read (i), x1 = d.read (i + 1), x2 = d.read (i + 2);
        const float c1 = 0.5f * (x1 - xm1), c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2, c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * f + c2) * f + c1) * f + x0;
    }

    struct V3 { float x, y, z; };
    static void positions (const Geometry& g, V3* src, V3& lis)
    {
        const RoomGeo& R = kRooms[g.room];
        for (int s = 0; s < kNumSections; ++s)
        {
            const float p = clampf (g.layout.pan[s], -1.0f, 1.0f), d = clampf (g.layout.depth[s], 0.05f, 1.0f);
            const float h = kSections[s].family == BRASS ? 2.0f : (kSections[s].family == WINDS ? 1.6f : 1.2f);
            src[s] = { R.W * 0.5f + p * d * R.stageR * 0.8f, R.stageY - std::sqrt (std::max (0.0f, 1.0f - p * p)) * d * R.stageR, h };
            src[s].y = std::max (src[s].y, 0.6f);
        }
        float lx = g.layout.listenerX, ly = std::max (0.2f, g.layout.listenerY);
        const float nrm = std::sqrt (lx * lx + ly * ly); lx /= nrm; ly /= nrm;
        lis = { clampf (R.W * 0.5f + lx * g.distance, 1.0f, R.W - 1.0f), clampf (R.stageY + ly * g.distance, R.stageY + 1.0f, R.L - 1.0f), 3.0f };
    }

    static void cardioids (const V3& v, float r, float& gl, float& gr)
    {
        // microphones face the stage (-y); left capsule turned 55 degrees towards -x
        const float s55 = 0.81915f, c55 = 0.57358f;
        const float ux = v.x / r, uy = v.y / r;
        gl = 0.5f + 0.5f * (-s55 * ux - c55 * uy);
        gr = 0.5f + 0.5f * (s55 * ux - c55 * uy);
    }

    void applyDirect (const Geometry& g, bool snap)
    {
        V3 src[kNumSections], lis; positions (g, src, lis);
        float rmin = 1e9f, rr[kNumSections];
        for (int s = 0; s < kNumSections; ++s)
        {
            const V3 v { src[s].x - lis.x, src[s].y - lis.y, src[s].z - lis.z };
            rr[s] = std::sqrt (v.x * v.x + v.y * v.y + v.z * v.z);
            if (s != SO) rmin = std::min (rmin, rr[s]);   // the soloist stands closer than anyone, and moves nobody else
            float gl, gr; cardioids (v, rr[s], gl, gr);
            panT[s] = clampf ((gr - gl) / std::max (gr + gl, 1e-3f) * 1.25f, -1.0f, 1.0f);
        }
        for (int s = 0; s < kNumSections; ++s)
        {
            dDelT[s] = std::max (0.0f, rr[s] - rmin) / 343.0f * sr;
            dGainT[s] = std::min (1.6f, std::pow (rmin / rr[s], 0.85f));
            const float air = clampf (20000.0f * std::exp (-rr[s] / 55.0f), 3000.0f, 20000.0f);
            airL[s].setCutoff (air, sr); airR[s].setCutoff (air, sr);
            if (snap) { dDel[s] = dDelT[s]; dGain[s] = dGainT[s]; }
        }
        refDist = rmin;
        smoothK = 1.0f - std::exp (-1.0f / (0.06f * sr));
    }
    float refDist = 5.0f;

    void compute (const Geometry& g, TapSet& out) const
    {
        const RoomGeo& R = kRooms[g.room];
        const float beta = std::sqrt (1.0f - R.absorb);
        V3 src[kNumSections], lis; positions (g, src, lis);
        float rmin = 1e9f, rdir[kNumSections];
        for (int s = 0; s < kNumSections; ++s)
        {
            const float dx = src[s].x - lis.x, dy = src[s].y - lis.y, dz = src[s].z - lis.z;
            rdir[s] = std::sqrt (dx * dx + dy * dy + dz * dz); if (s != SO) rmin = std::min (rmin, rdir[s]);
        }
        auto img = [] (float p, int n, float len) { return n == 0 ? p : (n < 0 ? -p : 2.0f * len - p); };
        for (int s = 0; s < kNumSections; ++s)
        {
            int k = 0;
            const float dg = std::min (1.6f, std::pow (rmin / rdir[s], 0.85f));
            for (int nx = -1; nx <= 1; ++nx)
                for (int ny = -1; ny <= 1; ++ny)
                    for (int nz = -1; nz <= 1; ++nz)
                    {
                        const int order = std::abs (nx) + std::abs (ny) + std::abs (nz);
                        if (order == 0 || order > 2 || k >= kTaps) continue;
                        const V3 p { img (src[s].x, nx, R.W), img (src[s].y, ny, R.L), img (src[s].z, nz, R.H) };
                        const V3 v { p.x - lis.x, p.y - lis.y, p.z - lis.z };
                        const float r = std::sqrt (v.x * v.x + v.y * v.y + v.z * v.z);
                        float gl, gr; cardioids (v, r, gl, gr);
                        const float a = dg * (rdir[s] / r) * std::pow (beta, (float) order) * 1.2f;
                        out.t[s].d[k] = std::clamp ((int) ((r - rmin) / 343.0f * sr), 0, kErLen - 4);
                        out.t[s].gl[k] = a * gl; out.t[s].gr[k] = a * gr;
                        ++k;
                    }
            for (; k < kTaps; ++k) { out.t[s].d[k] = 0; out.t[s].gl[k] = out.t[s].gr[k] = 0; }
        }
    }
};
} // namespace sk
