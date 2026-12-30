#include "Own.h"
#include <cmath>

namespace sk::own
{
namespace
{
float bellDb (const Mode& m, float hz)
{
    const float A = std::pow (10.0f, m.db / 40.0f), x = hz / m.hz, re = 1.0f - x * x, n = x * A / m.q, d = x / (A * m.q);
    return 10.0f * std::log10 ((re * re + n * n) / (re * re + d * d));
}
float aWeight (float f)   // power
{
    const float f2 = f * f, a = 12194.0f * 12194.0f * f2 * f2 / ((f2 + 424.36f) * std::sqrt ((f2 + 11599.3f) * (f2 + 544496.4f)) * (f2 + 148693636.0f)) * 1.2589f;
    return a * a;
}
float at (const std::vector<world::Pt>& c, float hz) { return world::Tables::at (c, hz); }

// how loud a sustained instrument is at one level of the engine, averaged over a few notes
float sustainedDb (int id)
{
    static const int notes[] = { 55, 60, 64, 69, 74 }; float s = 0.0f; SpecOut o; world::Player pl; pl.vowel = 3.0f;
    const auto& d = world::def (id);
    for (int m : notes)
    {
        SpecIn in; in.family = d.family; in.f0 = 440.0f * std::exp2 (((float) m - 69.0f) / 12.0f); in.dyn = 0.55f; in.kCap = 40;
        world::spectrum (id, in, pl, 0.5f, o);
        float p = 0.0f; for (int k = 0; k < o.K; ++k) p += o.a[k] * o.a[k] * aWeight (in.f0 * (float) (k + 1));
        s += o.levelDb + 10.0f * std::log10 (std::max (p, 1.0e-9f));
    }
    return s / 5.0f;
}
float sustainedRef()
{
    static const float r = [] { const world::BankScope none (nullptr); static const int ids[] = { world::ERHU, world::MORIN, world::GAMBA, world::FIDDLE, world::BANSURI, world::GUAN, world::SHENG, world::HAEGEUM, world::VIELLE, world::HARMONIUM }; float s = 0.0f; for (int i : ids) s += sustainedDb (i); return s / 10.0f; }();
    return r;
}
// a plucked one, by plucking it
float pluckedDb (const pluck::Def& d, const Mode* m)
{
    constexpr float sr = 32000.0f; constexpr int n = 9600; static const int notes[] = { 50, 57, 64, 71 }; float s = 0.0f;
    pluck::String str; str.prepare (sr, 77u);
    std::vector<float> l (64), r (64);
    for (int note : notes)
    {
        str.reset(); const float hz = 440.0f * std::exp2 (((float) note - 69.0f) / 12.0f);
        Bell b[kBodyModes]; for (int i = 0; i < kBodyModes; ++i) b[i].set (std::min (m[i].hz, 0.42f * sr), m[i].q, m[i].db, sr);
        SVF hi, lo; hi.set (500.0f, 0.6f, sr); lo.set (6500.0f, 0.6f, sr);   // roughly what the ear weighs
        str.strike (d, hz, 0.75f, 1.0f, 0.5f, 0.0f); str.gL = str.gR = 1.0f; double e = 0.0;
        for (int at = 0; at < n; at += 64)
        {
            std::fill (l.begin(), l.end(), 0.0f); std::fill (r.begin(), r.end(), 0.0f); str.setPitch (hz, 64); str.process (l.data(), r.data(), 64, 1.0f, 1.0f);
            for (float x : l) { for (auto& q : b) x = q.process (x); hi.tick (x); lo.tick (hi.hp); e += (double) lo.lp * lo.lp; }
        }
        s += d.level + 10.0f * (float) std::log10 (std::max (e / n, 1.0e-12));
    }
    return s / 4.0f;
}
float pluckedRef()
{
    static const float r = [] { const world::BankScope none (nullptr); static const int ids[] = { world::PIPA, world::RUAN, world::YATGA, world::OUD, world::LUTE, world::BOUZOUKI }; float s = 0.0f; for (int i : ids) s += pluckedDb (pluck::def (i), pluck::body (i)); return s / 6.0f; }();
    return r;
}
// a throat, singing "ah", as a response like any other
std::vector<world::Pt> curveOfVoice (int tract)
{
    alignas (32) float db[kMaxPartials]; float lv, nz; const int K = 40; world::tractResponse (tract, 3.0f, 110.0f, 1.0f, 1u, K, db, lv, nz);
    std::vector<world::Pt> c { { 55.0f, db[0] - 8.0f } }; for (int k = 0; k < K; ++k) c.push_back ({ 110.0f * (float) (k + 1), db[k] }); c.push_back ({ 7000.0f, db[K - 1] - 18.0f }); c.push_back ({ 14000.0f, db[K - 1] - 40.0f });
    float m = -200.0f; for (auto& p : c) m = std::max (m, p.db); for (auto& p : c) p.db -= m - 6.0f;
    return c;
}
} // namespace

void modesFromCurve (const std::vector<world::Pt>& curve, Mode* out)
{
    constexpr int n = 80; float f[n], r[n], mean = 0.0f, wsum = 0.0f;
    for (int i = 0; i < n; ++i) { f[i] = 95.0f * std::exp2 ((float) i / 12.0f); r[i] = at (curve, f[i]); const float w = f[i] > 200.0f && f[i] < 3000.0f ? 1.0f : 0.2f; mean += w * r[i]; wsum += w; }
    mean /= wsum; for (float& x : r) x = clampf (x - mean, -22.0f, 18.0f);
    for (int m = 0; m < kBodyModes; ++m)
    {   // the largest deviation left, as a bell as wide as it is; the sharpest ones come last
        int pk = 0; float best = -1.0f; for (int i = 0; i < n; ++i) { float s = 0.0f; int c = 0; const int w = m < 4 ? 4 : 2; for (int j = std::max (0, i - w); j <= std::min (n - 1, i + w); ++j) { s += r[j]; ++c; } s = std::fabs (s / (float) c) * (f[i] < 160.0f || f[i] > 6000.0f ? 0.6f : 1.0f); if (s > best) { best = s; pk = i; } }
        const float h = r[pk], sg = h < 0.0f ? -1.0f : 1.0f; int a = pk, b = pk; while (a > 0 && sg * r[a] > 0.5f * std::fabs (h)) --a; while (b < n - 1 && sg * r[b] > 0.5f * std::fabs (h)) ++b;
        const float oct = std::max (0.12f, (float) (b - a) / 12.0f), q = clampf (1.0f / (std::exp2 (0.5f * oct) - std::exp2 (-0.5f * oct)), 0.45f, 8.0f);
        out[m] = { f[pk], clampf (h, -14.0f, 14.0f), q };
        for (int i = 0; i < n; ++i) r[i] -= bellDb (out[m], f[i]);
    }
    // then every bell is moved, raised and widened a little at a time, for as long as that brings the whole closer
    float w[n]; for (int i = 0; i < n; ++i) w[i] = f[i] < 160.0f ? 0.4f : f[i] > 7000.0f ? 0.6f : 1.0f;
    float step = 1.0f, own_[n], cand[n];
    for (int round = 0; round < 9; ++round, step *= 0.75f)
        for (int m = 0; m < kBodyModes; ++m)
        {
            for (int i = 0; i < n; ++i) own_[i] = bellDb (out[m], f[i]);
            float now = 0.0f; for (int i = 0; i < n; ++i) now += w[i] * r[i] * r[i];
            for (int t = 0; t < 6; ++t)
            {
                Mode c = out[m]; const float sg = (t & 1) ? -1.0f : 1.0f;
                if (t < 2) c.db = clampf (c.db + sg * 3.0f * step, -18.0f, 18.0f); else if (t < 4) c.hz = clampf (c.hz * std::exp2 (sg * 0.25f * step), 60.0f, 14000.0f); else c.q = clampf (c.q * std::exp2 (sg * 0.6f * step), 0.4f, 10.0f);
                float e = 0.0f; for (int i = 0; i < n; ++i) { cand[i] = bellDb (c, f[i]); const float x = r[i] + own_[i] - cand[i]; e += w[i] * x * x; }
                if (e < now - 1.0e-3f) { now = e; out[m] = c; for (int i = 0; i < n; ++i) { r[i] += own_[i] - cand[i]; own_[i] = cand[i]; } }
            }
        }
}

std::vector<world::Pt> curveFromModes (const Mode* m)
{
    std::vector<world::Pt> c; for (float f = 60.0f; f < 16000.0f; f *= 1.1225f) { float s = 0.0f; for (int i = 0; i < kBodyModes; ++i) s += bellDb (m[i], f); c.push_back ({ f, s }); }
    return c;
}

void compose (const Recipes& R, pluck::Bank& B, uint32_t serial)
{
    using namespace world;
    B.serial = serial;
    for (int i = 0; i < kOwn; ++i)
    {
        const Recipe& q = R[(size_t) i]; Own& o = B.own[i];
        if (q.on && o.on && q.key != 0 && q.key == B.key[i]) continue;
        B.key[i] = q.key; o.on = false; if (! q.on) continue;
        const BankScope none (nullptr);
        auto idOf = [] (const Part& p) { return p.taught != nullptr ? -1 : p.id <= SYMPHONIC || p.id >= kInstruments || p.id == NOBODY || isOwn (p.id) ? (int) SOLO_VIOLIN : p.id; };
        auto defOf = [&] (const Part& p) -> const Def& { return p.taught != nullptr ? p.taught->def : def (idOf (p)); };
        auto pluckOf = [&] (const Part& p) -> const pluck::Def& { return p.taught != nullptr ? p.taught->pluck : pluck::def (idOf (p)); };
        auto modesOf = [&] (const Part& p) { return p.taught != nullptr ? p.taught->modes : pluck::body (idOf (p)); };
        const Def &S = defOf (q.source), &Y = defOf (q.body), &H = defOf (q.habits);
        const bool pl = S.kind == K_PLUCKED, ypl = Y.kind == K_PLUCKED;
        o.src = idOf (q.source); o.body = idOf (q.body); o.hab = idOf (q.habits); o.shift = (q.size - 0.5f) * 2.4f;
        const float scale = std::exp2 (-o.shift);
        Def D = S; D.name = "own";
        // ---- the body
        auto shapeOf = [&] (const Part& p) { const Def& d = defOf (p); return d.kind == K_PLUCKED ? curveFromModes (modesOf (p)) : d.tract >= 0 ? curveOfVoice (d.tract) : d.curve; };
        const float two = q.bare ? 0.0f : clampf (q.bodyMix, 0.0f, 1.0f); const bool blend = two > 0.004f, changed = blend || q.bare; const Def& Y2 = defOf (blend ? q.body2 : q.body);
        std::vector<Pt> shape = shapeOf (q.body);
        if (q.bare) shape = { { 60.0f, 0.0f }, { 5000.0f, 0.0f }, { 14000.0f, -12.0f } };
        else if (blend)
        {   // both bodies, every resonance as strong as its share. Around their own middle, so that it is their shapes that mix
            const auto other = shapeOf (q.body2); auto middle = [&] (const std::vector<Pt>& c) { float s = 0.0f; int n = 0; for (float f = 200.0f; f < 4000.0f; f *= 1.19f, ++n) s += at (c, f); return s / (float) n; };
            const float m1 = middle (shape), m2 = middle (other); std::vector<Pt> mix; for (float f = 60.0f; f < 16000.0f; f *= 1.0801f) mix.push_back ({ f, lerpf (at (shape, f) - m1, at (other, f) - m2, two) }); shape = std::move (mix);
        }
        D.tract = -1; D.curve = {}; D.ringing = q.bare ? 0.0f : lerpf (Y.ringing, Y2.ringing, two);
        if (pl)
        {
            if (ypl && ! changed) { const Mode* m = modesOf (q.body); for (int k = 0; k < kBodyModes; ++k) B.body[i][k] = m[k]; } else modesFromCurve (shape, B.body[i]);
            for (int k = 0; k < kBodyModes; ++k) B.body[i][k].hz = clampf (B.body[i][k].hz * scale, 40.0f, 15000.0f);
        }
        else if (! ypl && Y.tract >= 0 && ! changed) { D.tract = Y.tract; D.ripple = Y.ripple; }   // a real throat: its vowels keep moving
        else { D.curve = shape; D.ripple = q.bare ? 1.0f : lerpf (ypl ? 4.0f : Y.ripple, Y2.kind == K_PLUCKED ? 4.0f : Y2.ripple, two); }
        if (o.body >= 0 && ! pl && (Y.tract < 0 || changed)) { D.h1 = S.h1; }
        // ---- the habits
        D.orn = H.orn; D.vibCents = H.vibCents; D.vibHz = H.vibHz; D.vibVar = H.vibVar; D.vibDelay = H.vibDelay; D.vibAm = H.vibAm;
        D.glide = H.glide; D.scoop = H.scoop; if (! pl && H.kind != K_PLUCKED) { D.rough = H.rough; D.attack = std::sqrt (std::max (0.05f, S.attack * H.attack)); }
        if (! pl && H.kind == K_PLUCKED) D.rough = std::max (0.8f, S.rough);
        if (sourceOf (o.src) != THROAT && drones (o.src) == nullptr) { D.top = 127; D.bottom = 0; }   // plays anything
        if (const float h2 = clampf (q.habitMix, 0.0f, 1.0f); h2 > 0.004f && ! q.plain)
        {   // two ways of playing: everything that can be more or less is in between; the ornaments are those of whoever has the larger share
            const Def& J = defOf (q.habits2); auto mix = [h2] (float& x, float y) { x = lerpf (x, y, h2); };
            mix (D.vibCents, J.vibCents); mix (D.vibHz, J.vibHz); mix (D.vibVar, J.vibVar); mix (D.vibDelay, J.vibDelay); mix (D.vibAm, J.vibAm); mix (D.glide, J.glide); mix (D.scoop, J.scoop);
            if (! pl) { mix (D.rough, J.kind == K_PLUCKED ? std::max (0.8f, S.rough) : J.rough); if (J.kind != K_PLUCKED) mix (D.attack, std::sqrt (std::max (0.05f, S.attack * J.attack))); }
            if (h2 > 0.5f) { D.orn = J.orn; o.hab = idOf (q.habits2); }
        }
        if (q.plain) { D.orn = O_PLAIN; D.vibCents = 0.0f; D.vibAm = 0.0f; D.glide = 1.0f; D.scoop = 0.0f; if (! pl) D.rough = std::min (D.rough, 0.8f); }
        // ---- the five controls
        const float b = q.bright - 0.5f, z = q.noise - 0.5f;
        D.tilt += 8.0f * b; D.airDb += 26.0f * z; D.airSize *= std::exp2 (-0.7f * o.shift); D.vibCents *= 2.0f * q.vibrato; D.attack *= std::exp2 (4.0f * (q.start - 0.5f));
        if (pl)
        {
            pluck::Def p = pluckOf (q.source); const float edge = std::exp2 (-3.4f * b + 2.6f * (q.start - 0.5f));
            p.softMs *= edge; p.hardMs *= edge; p.nail *= std::exp2 (4.0f * z - 1.6f * (q.start - 0.5f)); p.t60 *= std::exp2 (0.35f * o.shift); p.level = 0.0f;
            p.level = clampf (pluckedRef() - pluckedDb (p, B.body[i]), -24.0f, 24.0f); B.string[i] = p;
        }
        // one whole instrument, not two halves: then everything that was measured about it holds
        const bool whole = ! pl && ! changed && o.shift > -0.02f && o.shift < 0.02f; o.like = -1; o.knows = o.starts = false; const float* resonances = nullptr;
        if (q.source.taught != nullptr && ! pl)
        {
            const auto& T = *q.source.taught; o.starts = T.starts;
            if (T.starts || T.grid) o.mine = T.model;
            if (whole && T.grid && q.body.taught == q.source.taught && T.body.size() >= (size_t) kBins + 2) { o.knows = true; resonances = T.body.data(); }
            else if (T.starts) { o.mine.grid = {}; }
        }
        else if (whole && o.src >= SOLO_VIOLIN && o.src <= SOLO_TUBA && o.body == o.src) { o.like = o.src - SOLO_VIOLIN; resonances = players::tables().body[o.like]; }
        o.def = D; Tables::fill (o.def, OWN1 + i, o, resonances); o.on = true;
        if (! pl)
        {   // level it against the others
            o.def.levelDb = 0.0f; float l; { const BankScope mine (&B); l = sustainedDb (OWN1 + i); }
            o.def.levelDb = clampf (sustainedRef() - l, -24.0f, 24.0f);
        }
    }
}
} // namespace sk::own
