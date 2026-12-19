// syntkiestra: late reverberation, built on CloudSeedCore (MIT, Ghost Note Audio).
//
// CloudSeed's late lines are a set of modulated, diffused feedback delay lines with
// per-line damping. It is run in fixed 64-sample blocks through a FIFO, so its internal loop
// delay never depends on the host's buffer size. The 64 samples of latency this adds to the
// wet path are taken off the pre-delay, so the timing you set is the timing you hear.
// Its delay buffers are sized for the sample rate (about 9 MB at 48 kHz), so it lives on the heap and is
// created once in prepare(), never on the audio thread.
#pragma once
#include <memory>
#include "Dsp.h"
#include "../../third_party/CloudSeedCore/DSP/ReverbController.h"

namespace sk
{
class Reverb
{
public:
    static constexpr int kBlock = 64;

    void prepare (float sampleRate)
    {
        sr = sampleRate;
        if (! ctl) ctl = std::make_unique<Cloudseed::ReverbController> ((int) sr);
        ctl->SetSamplerate ((int) sr);
        appliedRoom = -1;
        configure (room, decayS, predelayMs, true);
        ctl->ClearBuffers();
        pos = 0;
        std::fill (std::begin (inL), std::end (inL), 0.0f); std::fill (std::begin (inR), std::end (inR), 0.0f);
        std::fill (std::begin (outL), std::end (outL), 0.0f); std::fill (std::begin (outR), std::end (outR), 0.0f);
        fade = 1.0f; fadeDir = 0;
    }

    // Called once per engine block. Room changes fade the tail out, rebuild, and fade back in.
    // quality: 0 eco runs a lighter network (half the delay lines, fewer diffusers)
    void setParams (int newRoom, float newDecayS, float newPredelayMs, int newQuality = 1)
    {
        room = newRoom; quality = newQuality;
        if ((appliedRoom != room || appliedEco != (quality == 0)) && fadeDir == 0) fadeDir = -1;
        if (std::fabs (newDecayS - decayS) > 1.0e-3f) { decayS = newDecayS; if (fadeDir == 0) setDecay (decayS); }
        if (std::fabs (newPredelayMs - predelayMs) > 0.05f) { predelayMs = newPredelayMs; if (fadeDir == 0) setPredelay (predelayMs); }
    }

    // In-place: adds the late reverb of (xl, xr) times gain to (yl, yr).
    void process (const float* xl, const float* xr, float* yl, float* yr, int n, float gain)
    {
        if (! ctl) return;
        const float fadeStep = 1.0f / (0.03f * sr);
        for (int i = 0; i < n; ++i)
        {
            inL[pos] = xl[i]; inR[pos] = xr[i];
            const float g = gain * fade;
            yl[i] += outL[pos] * g; yr[i] += outR[pos] * g;
            if (fadeDir < 0) { fade -= fadeStep; if (fade <= 0.0f) { fade = 0.0f; configure (room, decayS, predelayMs, false); ctl->ClearBuffers(); fadeDir = 1; } }
            else if (fadeDir > 0) { fade += fadeStep; if (fade >= 1.0f) { fade = 1.0f; fadeDir = 0; } }
            if (++pos == kBlock)
            {
                // once the input has been silent longer than the tail, stop running the network
                float e = 0.0f;
                for (int k = 0; k < kBlock; ++k) e += inL[k] * inL[k] + inR[k] * inR[k];
                silent = e < 1.0e-14f ? silent + kBlock : 0;
                if (silent < (int) ((decayS * 1.6f + 0.2f + predelayMs * 0.001f) * sr) || fadeDir != 0)
                    ctl->Process (inL, inR, outL, outR, kBlock);
                else
                {
                    std::fill (std::begin (outL), std::end (outL), 0.0f); std::fill (std::begin (outR), std::end (outR), 0.0f);
                }
                pos = 0;
            }
        }
    }

    void clear()
    {
        if (ctl) ctl->ClearBuffers();
        pos = 0; silent = 0;
        std::fill (std::begin (inL), std::end (inL), 0.0f); std::fill (std::begin (inR), std::end (inR), 0.0f);
        std::fill (std::begin (outL), std::end (outL), 0.0f); std::fill (std::begin (outR), std::end (outR), 0.0f);
    }

private:
    std::unique_ptr<Cloudseed::ReverbController> ctl;
    float sr = 48000.0f;
    int room = 1, appliedRoom = -1, quality = 1;
    bool appliedEco = false;
    float decayS = 3.0f, predelayMs = 20.0f;
    float inL[kBlock] {}, inR[kBlock] {}, outL[kBlock] {}, outR[kBlock] {};
    int pos = 0, silent = 0;
    float fade = 1.0f; int fadeDir = 0;

    // inverse scalings of CloudSeed's parameter curves
    static double inv4oct (double y) { return std::log2 (1.0 + y * 15.0) / 4.0; }
    static double inv3oct (double y) { return std::log2 (1.0 + y * 7.0) / 3.0; }
    static double inv3dec (double y) { return std::log10 (1.0 + y * 999.0) / 3.0; }
    static double inv2dec (double y) { return std::log10 (1.0 + y * 99.0) / 2.0; }
    static double inv1dec (double y) { return std::log10 (1.0 + y * 9.0); }
    static double cutNorm (double hz) { return std::clamp (inv4oct ((hz - 400.0) / 19600.0), 0.0, 1.0); }

    void set (int id, double v) { ctl->SetParameter (id, std::clamp (v, 0.0, 1.0)); }
    void setDecay (float s) { set (Cloudseed::Parameter::LateLineDecay, inv3dec ((std::max (s, 0.06f) - 0.05) / 59.95)); }
    void setPredelay (float ms)
    {
        const double eff = std::max (0.0, (double) ms - 1000.0 * kBlock / sr);
        set (Cloudseed::Parameter::TapPredelay, inv1dec (eff / 500.0));
    }

    void configure (int r, float decay, float predelay, bool)
    {
        using namespace Cloudseed::Parameter;
        struct Prog { double lineMs, diffMs, earlyMs, lowShelfDb, highShelfDb, highShelfHz, lowpassHz, mod, seed; int lines, diffStages; };
        static const Prog progs[3] = {
            { 55.0, 22.0, 18.0, -2.0, -4.0, 3500.0, 11000.0, 0.10, 0.11, 6, 3 },   // studio
            { 135.0, 45.0, 38.0, -3.0, -6.0, 3000.0, 9000.0, 0.16, 0.37, 8, 4 },   // hall
            { 260.0, 70.0, 60.0, -1.5, -9.0, 2600.0, 7000.0, 0.22, 0.73, 12, 6 },  // cathedral
        };
        Prog p = progs[std::clamp (r, 0, 2)];
        appliedEco = quality == 0;
        if (appliedEco) { p.lines = std::max (3, p.lines / 2); p.diffStages = std::max (2, p.diffStages - 1); }
        set (Interpolation, 1.0);
        set (LowCutEnabled, 1.0);  set (LowCut, inv4oct ((70.0 - 20.0) / 980.0));
        set (HighCutEnabled, 1.0); set (HighCut, cutNorm (13000.0));
        set (InputMix, 0.25);
        set (DryOut, 0.0); set (EarlyOut, 0.72); set (LateOut, 1.0);
        set (TapEnabled, 0.0); set (TapCount, 0.2); set (TapDecay, 1.0); set (TapLength, 0.5);
        set (EarlyDiffuseEnabled, 1.0);
        set (EarlyDiffuseCount, (p.diffStages + 2 - 1 + 0.5) / 11.999);
        set (EarlyDiffuseDelay, (p.earlyMs - 10.0) / 90.0);
        set (EarlyDiffuseModAmount, p.mod * 0.6);
        set (EarlyDiffuseFeedback, 0.72);
        set (EarlyDiffuseModRate, inv2dec (0.35 / 5.0));
        set (LateMode, 1.0);
        set (LateLineCount, (p.lines - 1 + 0.5) / 11.999);
        set (LateDiffuseEnabled, 1.0);
        set (LateDiffuseCount, (p.diffStages - 1 + 0.5) / 7.999);
        set (LateLineSize, inv2dec ((p.lineMs - 20.0) / 980.0));
        set (LateLineModAmount, p.mod);
        set (LateDiffuseDelay, (p.diffMs - 10.0) / 90.0);
        set (LateDiffuseModAmount, p.mod);
        set (LateLineModRate, inv2dec (0.28 / 5.0));
        set (LateDiffuseFeedback, 0.7);
        set (LateDiffuseModRate, inv2dec (0.4 / 5.0));
        set (EqLowShelfEnabled, 1.0); set (EqLowFreq, inv3oct ((220.0 - 20.0) / 980.0)); set (EqLowGain, (p.lowShelfDb + 20.0) / 20.0);
        set (EqHighShelfEnabled, 1.0); set (EqHighFreq, cutNorm (p.highShelfHz)); set (EqHighGain, (p.highShelfDb + 20.0) / 20.0);
        set (EqLowpassEnabled, 1.0); set (EqCutoff, cutNorm (p.lowpassHz));
        set (EqCrossSeed, 0.65);
        set (SeedTap, p.seed); set (SeedDiffusion, std::fmod (p.seed * 3.1, 1.0)); set (SeedDelay, std::fmod (p.seed * 5.7, 1.0)); set (SeedPostDiffusion, std::fmod (p.seed * 7.3, 1.0));
        setDecay (decay);
        setPredelay (predelay);
        appliedRoom = r;
    }
};
} // namespace sk
