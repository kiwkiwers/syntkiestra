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
    float pan[7] { -0.92f, -0.37f, 0.34f, 0.92f, 0.95f, -0.03f, 0.017f };
    float depth[7] { 0.37f, 0.37f, 0.37f, 0.37f, 0.74f, 0.68f, 0.885f };
    uint8_t mute[7] {};
    uint8_t solo[7] {};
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
        for (int s = 0; s < 7; ++s)
        {
            er[s].prepare (kErLen);
            dirL[s].prepare (kDirLen);
            dirR[s].prepare (kDirLen);
        }
        bleedL.prepare (4096); bleedR.prepare (4096);
        bleedLp[0].setCutoff (3800.0f, sr); bleedLp[1].setCutoff (3800.0f, sr);
        haveGeo = false; fadePos = kFade;
        reset();
    }
    void reset()
    {
        for (int s = 0; s < 7; ++s)
        {
            er[s].clear(); dirL[s].clear(); dirR[s].clear();
            airL[s].reset(); airR[s].reset();
        }
        bleedL.clear(); bleedR.clear();
        erAirL.reset(); erAirR.reset();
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

    // sec*: per-section stereo buses (n samples). Adds the direct sound, early reflections and
    // bleed to outL/outR. erLevel scales the reflections, bleed is 0..1.
    void process (float* const* secL, float* const* secR, const bool* secActive, float* outL, float* outR,
                  int n, float erLevel, float bleed)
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
        erAirL.setCutoff (airA, sr); erAirR.setCutoff (airA, sr);
        const float bleedGain = bleed * 0.22f;
        const int bd1 = (int) (0.0090f * sr), bd2 = (int) (0.0135f * sr);

        for (int i = 0; i < n; ++i)
        {
            const bool fading = fadePos < kFade;
            const float fade = fading ? (float) fadePos / (float) kFade : 1.0f;
            const float wA = fading ? std::sin (0.5f * kPi * fade) : 1.0f, wB = fading ? std::cos (0.5f * kPi * fade) : 0.0f;
            float l = 0, r = 0, el = 0, erR = 0, bl = 0;
            for (int s = 0; s < 7; ++s)
            {
                // smoothed direct delay, gain and air absorption per section
                dDel[s] += (dDelT[s] - dDel[s]) * smoothK;
                dGain[s] += (dGainT[s] - dGain[s]) * smoothK;
                const float xl = secL[s][i], xr = secR[s][i];
                dirL[s].push (xl); dirR[s].push (xr);
                const float m = 0.5f * (xl + xr);
                er[s].push (m);
                if (! secActive[s] && quietCount[s] > kErLen) continue;
                float yl = hermite (dirL[s], dDel[s]) * dGain[s];
                float yr = hermite (dirR[s], dDel[s]) * dGain[s];
                yl = airL[s].process (yl); yr = airR[s].process (yr);
                l += yl; r += yr;
                bl += m * dGain[s];
                const auto& ta = A.t[s];
                for (int k = 0; k < kTaps; ++k)
                {
                    const float x = er[s].read (ta.d[k]);
                    el += x * ta.gl[k] * wA; erR += x * ta.gr[k] * wA;
                }
                if (fading)
                {
                    const auto& tb = B.t[s];
                    for (int k = 0; k < kTaps; ++k)
                    {
                        const float x = er[s].read (tb.d[k]);
                        el += x * tb.gl[k] * wB; erR += x * tb.gr[k] * wB;
                    }
                }
            }
            bleedL.push (bl); bleedR.push (bl);
            const float b1 = bleedLp[0].process (bleedL.read (bd1)) * bleedGain;
            const float b2 = bleedLp[1].process (bleedR.read (bd2)) * bleedGain;
            outL[i] += l + erAirL.process (el) * erLevel + b1;
            outR[i] += r + erAirR.process (erR) * erLevel + b2;
            if (fadePos < kFade) ++fadePos;
        }
        for (int s = 0; s < 7; ++s) quietCount[s] = secActive[s] ? 0 : quietCount[s] + n;
    }

private:
    struct SecTaps { int d[kTaps]; float gl[kTaps], gr[kTaps]; };
    struct TapSet { SecTaps t[7]; };
    TapSet sets[2];
    int cur = 0, fadePos = kFade;
    bool haveGeo = false, havePending = false;
    Geometry pendingGeo, currentGeo;
    float sr = 48000.0f;
    DelayBuf er[7], dirL[7], dirR[7], bleedL, bleedR;
    OnePoleLP airL[7], airR[7], erAirL, erAirR, bleedLp[2];
    float dDel[7] {}, dDelT[7] {}, dGain[7] { 1, 1, 1, 1, 1, 1, 1 }, dGainT[7] { 1, 1, 1, 1, 1, 1, 1 }, panT[7] {};
    int quietCount[7] {};
    float smoothK = 0.001f;

    static bool sameGeo (const Geometry& a, const Geometry& b)
    {
        if (a.room != b.room || std::fabs (a.distance - b.distance) > 0.02f) return false;
        for (int s = 0; s < 7; ++s)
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
        for (int s = 0; s < 7; ++s)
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
        V3 src[7], lis; positions (g, src, lis);
        float rmin = 1e9f, rr[7];
        for (int s = 0; s < 7; ++s)
        {
            const V3 v { src[s].x - lis.x, src[s].y - lis.y, src[s].z - lis.z };
            rr[s] = std::sqrt (v.x * v.x + v.y * v.y + v.z * v.z);
            rmin = std::min (rmin, rr[s]);
            float gl, gr; cardioids (v, rr[s], gl, gr);
            panT[s] = clampf ((gr - gl) / std::max (gr + gl, 1e-3f) * 1.25f, -1.0f, 1.0f);
        }
        for (int s = 0; s < 7; ++s)
        {
            dDelT[s] = (rr[s] - rmin) / 343.0f * sr;
            dGainT[s] = std::pow (rmin / rr[s], 0.85f);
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
        V3 src[7], lis; positions (g, src, lis);
        float rmin = 1e9f, rdir[7];
        for (int s = 0; s < 7; ++s)
        {
            const float dx = src[s].x - lis.x, dy = src[s].y - lis.y, dz = src[s].z - lis.z;
            rdir[s] = std::sqrt (dx * dx + dy * dy + dz * dz); rmin = std::min (rmin, rdir[s]);
        }
        auto img = [] (float p, int n, float len) { return n == 0 ? p : (n < 0 ? -p : 2.0f * len - p); };
        for (int s = 0; s < 7; ++s)
        {
            int k = 0;
            const float dg = std::pow (rmin / rdir[s], 0.85f);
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
                        out.t[s].d[k] = std::min (kErLen - 4, (int) ((r - rmin) / 343.0f * sr));
                        out.t[s].gl[k] = a * gl; out.t[s].gr[k] = a * gr;
                        ++k;
                    }
            for (; k < kTaps; ++k) { out.t[s].d[k] = 0; out.t[s].gl[k] = out.t[s].gr[k] = 0; }
        }
    }
};
} // namespace sk
