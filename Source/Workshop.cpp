#include "Workshop.h"

namespace workshop
{
namespace
{
using namespace sk;
float num (const juce::var& v, float d, float lo, float hi)
{
    if (! (v.isDouble() || v.isInt() || v.isInt64() || v.isBool())) return d;
    const float x = (float) (double) v; return std::isfinite (x) ? juce::jlimit (lo, hi, x) : d;
}
juce::var points (const std::vector<world::Pt>& c)
{
    juce::Array<juce::var> a; for (const auto& p : c) { a.add (std::round (p.hz * 10.0f) / 10.0); a.add (std::round (p.db * 10.0f) / 10.0); } return a;
}
bool points (const juce::var& v, std::vector<world::Pt>& c, float lo, float hi)
{
    auto* a = v.getArray(); if (a == nullptr || a->size() > 400) return false;
    c.clear(); float last = 0.0f;
    for (int i = 0; i + 1 < a->size(); i += 2) { const float hz = num ((*a)[i], 0.0f, 1.0f, 40000.0f); if (hz <= last) return false; last = hz; c.push_back ({ hz, num ((*a)[i + 1], 0.0f, lo, hi) }); }
    return true;
}
// the numbers of a plucked string, in the order of pluck::Def, with the range each may have
constexpr int kPluckFields = pluck::kOwnFields;   // (nobody's own string is the measured harp's or a piano's)
constexpr float kPluckLo[kPluckFields] = { 0.1f, -1.0f, 0.02f, 0.0f, 0.03f, 0.02f, 0.01f, 0.0f, 1.0f, 0.0f, 0.0f, -40.0f, 0.0f, 0.5f, 0.0f, 0.0f };
constexpr float kPluckHi[kPluckFields] = { 30.0f, 2.0f, 20.0f, 0.002f, 0.5f, 4.0f, 3.0f, 2.0f, 8.0f, 1.0f, 8.0f, 40.0f, 1.0f, 30.0f, 2.0f, 3.0f };
}

juce::var toVar (const own::Taught& t)
{
    auto* o = new juce::DynamicObject(); const auto& d = t.def;
    auto put = [o] (const char* k, float x) { o->setProperty (k, std::round (x * 1000.0f) / 1000.0); };
    o->setProperty ("plucked", t.plucked); o->setProperty ("kind", d.kind); o->setProperty ("orn", d.orn); o->setProperty ("air", d.airClass);
    put ("soft", d.soft); put ("even", d.even); put ("h1", d.h1); put ("ripple", d.ripple); put ("airDb", d.airDb);
    put ("vibCents", d.vibCents); put ("vibHz", d.vibHz); put ("vibVar", d.vibVar); put ("vibAm", d.vibAm); put ("vibDelay", d.vibDelay);
    put ("attack", d.attack); put ("glide", d.glide); put ("scoop", d.scoop); put ("rough", d.rough); put ("breaths", d.breaths);
    o->setProperty ("curve", points (d.curve)); o->setProperty ("loud", points (d.loud));
    if (t.plucked)
    {
        juce::Array<juce::var> p, m; const float* q = &t.pluck.t60; for (int i = 0; i < kPluckFields; ++i) p.add ((double) q[i]);
        for (const auto& b : t.modes) { m.add (std::round (b.hz)); m.add (std::round (b.db * 10.0f) / 10.0); m.add (std::round (b.q * 100.0f) / 100.0); }
        o->setProperty ("string", p); o->setProperty ("modes", m);
    }
    if (t.grid || t.starts)
    {   // height and loudness at the sixteen measured harmonics, tenths of a decibel; the beginnings in hundredths
        using namespace players::data; const auto& M = t.model;
        if (t.grid)
        {
            std::vector<float> v ((size_t) (M.grid.regs * kDyn * kKnots)); players::gather (M.grid, v.data()); juce::Array<juce::var> a; for (float x : v) a.add ((int) std::lround (x * 10.0f));
            o->setProperty ("grid", a); put ("gridLo", M.grid.lo); put ("gridHi", M.grid.hi); o->setProperty ("gridRegs", M.grid.regs);
        }
        if (t.starts)
        {
            juce::Array<juce::var> a, b, c; for (int d = 0; d < kDyn; ++d) for (int g = 0; g < 2; ++g) { a.add (std::round (M.start.ms[d][g] * 10.0f) / 10.0); for (int p = 0; p < kParts; ++p) for (int i = 0; i < kTimes; ++i) b.add ((int) std::lround (M.start.part[d][g][p][i] * 100.0f)); }
            c.add ((double) M.life.slow); c.add ((double) M.life.fast); for (float x : M.life.at) c.add (std::round (x * 1000.0f) / 1000.0);
            const auto& S = M.slur; for (float x : { S.dip[0][0], S.dip[0][1], S.dip[1][0], S.dip[1][1], S.high, S.fall, S.rise, S.highRise, S.glide[0], S.glide[1] }) c.add ((double) x);
            o->setProperty ("startMs", a); o->setProperty ("start", b); o->setProperty ("life", c);
        }
    }
    return juce::var (o);
}

bool fromVar (const juce::var& v, own::Taught& t)
{
    if (! v.isObject()) return false;
    auto& d = t.def; d = {}; d.name = "taught"; d.top = 127; d.tilt = -6.0f; d.airSize = 1.0f;
    t.plucked = (bool) v["plucked"];
    d.kind = t.plucked ? world::K_PLUCKED : (int) num (v["kind"], world::K_BOWED, world::K_BOWED, world::K_VOICE); if (! t.plucked && d.kind == world::K_PLUCKED) d.kind = world::K_BOWED;
    d.family = t.plucked || d.kind == world::K_BOWED ? STRINGS : WINDS;
    d.orn = (int) num (v["orn"], world::O_PLAIN, 0, world::kOrns - 1); d.airClass = (int) num (v["air"], air::VIOLIN, 0, air::kClasses - 1);
    d.soft = num (v["soft"], 3, 0, 8); d.even = num (v["even"], 0, -30, 12); d.h1 = num (v["h1"], 0, -20, 20); d.ripple = num (v["ripple"], 4, 0, 10); d.airDb = num (v["airDb"], 0, -30, 30);
    d.vibCents = num (v["vibCents"], 10, 0, 250); d.vibHz = num (v["vibHz"], 5.4f, 0.5f, 12); d.vibVar = num (v["vibVar"], 0.4f, 0, 1); d.vibAm = num (v["vibAm"], 0.5f, -8, 8); d.vibDelay = num (v["vibDelay"], 1, 0, 4);
    d.attack = num (v["attack"], 1, 0.05f, 5); d.glide = num (v["glide"], 1, 0.1f, 4); d.scoop = num (v["scoop"], 0.1f, 0, 1); d.rough = num (v["rough"], 1.5f, 0, 10); d.breaths = num (v["breaths"], 1, 0, 2);
    if (! points (v["curve"], d.curve, -90, 50) || d.curve.size() < 2) return false;
    if (! points (v["loud"], d.loud, -30, 50)) d.loud.clear();
    if (t.plucked)
    {
        auto* p = v["string"].getArray(); auto* m = v["modes"].getArray(); if (p == nullptr || m == nullptr || p->size() < kPluckFields || m->size() < 3 * kBodyModes) return false;
        const auto& def = pluck::def (world::LUTE); const float* std_ = &def.t60; float* q = &t.pluck.t60;
        for (int i = 0; i < kPluckFields; ++i) q[i] = num ((*p)[i], std_[i], kPluckLo[i], kPluckHi[i]);
        for (int i = 0; i < kBodyModes; ++i) t.modes[i] = { num ((*m)[3 * i], 500, 30, 18000), num ((*m)[3 * i + 1], 0, -24, 24), num ((*m)[3 * i + 2], 1, 0.2f, 20) };
        return true;
    }
    {   // (instruments taught before 2.1 have none of this: they sound as they did)
        using namespace players::data; auto& M = t.model; const int regs = (int) num (v["gridRegs"], 0, 0, kReg); auto* g = v["grid"].getArray(); t.grid = t.starts = false;
        if (g != nullptr && regs > 0 && g->size() == regs * kDyn * kKnots)
        {
            std::vector<float> q; for (const auto& x : *g) q.push_back (0.1f * num (x, -600, -2000, 400)); const float lo = num (v["gridLo"], 48, 0, 127); players::spread (q.data(), regs, lo, num (v["gridHi"], 84, 0, 127), M.grid); t.grid = true;
            t.body.resize ((size_t) players::kBins + 2); for (int b = 0; b < players::kBins + 2; ++b) t.body[(size_t) b] = world::Tables::at (d.curve, 20.0f * std::exp2 ((float) b / players::kBinsPerOct));
        }
        auto *a = v["startMs"].getArray(), *b = v["start"].getArray(), *c = v["life"].getArray();
        if (a != nullptr && b != nullptr && c != nullptr && a->size() == 2 * kDyn && b->size() == 2 * kDyn * kParts * kTimes && c->size() == 2 + kParts + 10)
        {
            for (int i = 0; i < 2 * kDyn; ++i) { M.start.ms[i / 2][i % 2] = num ((*a)[i], 100, 4, 1000); for (int p = 0; p < kParts; ++p) for (int k = 0; k < kTimes; ++k) M.start.part[i / 2][i % 2][p][k] = 0.01f * num ((*b)[(i * kParts + p) * kTimes + k], 100, 0, 200); }
            M.life.slow = num ((*c)[0], 1, 0, 4); M.life.fast = num ((*c)[1], 1, 0, 4); for (int p = 0; p < kParts; ++p) M.life.at[p] = num ((*c)[2 + p], 1, 0, 3);
            float* S[10] = { &M.slur.dip[0][0], &M.slur.dip[0][1], &M.slur.dip[1][0], &M.slur.dip[1][1], &M.slur.high, &M.slur.fall, &M.slur.rise, &M.slur.highRise, &M.slur.glide[0], &M.slur.glide[1] };
            for (int i = 0; i < 10; ++i) *S[i] = num ((*c)[2 + kParts + i], 10, i < 5 ? 0.0f : 3.0f, i < 5 ? 24.0f : 200.0f);
            t.starts = true;
        }
    }
    return true;
}

own::Recipes toRecipes (const juce::var& v)
{
    own::Recipes r; std::vector<std::shared_ptr<const own::Taught>> taught; std::vector<juce::int64> marks;
    if (auto* a = v["taught"].getArray())
        for (const auto& x : *a) { auto t = std::make_shared<own::Taught>(); taught.push_back (fromVar (x, *t) ? t : nullptr); marks.push_back (juce::JSON::toString (x, true).hashCode64()); if (taught.size() >= 32) break; }
    auto* s = v["slots"].getArray(); if (s == nullptr) return r;
    for (int i = 0; i < juce::jmin (world::kOwn, s->size()); ++i)
    {
        const auto& x = (*s)[i]; if (! x.isObject()) continue;
        auto& o = r[(size_t) i]; juce::int64 key = juce::JSON::toString (x, true).hashCode64();
        auto part = [&] (const char* k)
        {
            own::Part p; const auto q = x[k];
            if (q.isString()) { const int n = q.toString().substring (1).getIntValue(); if (n >= 0 && n < (int) taught.size()) { p.taught = taught[(size_t) n]; key = key * 31 + marks[(size_t) n]; } }
            else { p.id = (int) num (q, world::SOLO_VIOLIN, 1, world::kInstruments - 1); if (world::isOwn (p.id) || p.id == world::NOBODY) p.id = world::SOLO_VIOLIN; }
            return p;
        };
        o.on = true; o.source = part ("src"); o.body = part ("body"); o.habits = part ("hab");
        if (! x["body2"].isVoid()) { o.body2 = part ("body2"); o.bodyMix = num (x["bmix"], 0.0f, 0, 1); }
        if (! x["hab2"].isVoid()) { o.habits2 = part ("hab2"); o.habitMix = num (x["hmix"], 0.0f, 0, 1); }
        o.bare = (bool) x["bare"]; o.plain = (bool) x["plain"];
        o.size = num (x["size"], 0.5f, 0, 1); o.bright = num (x["bright"], 0.5f, 0, 1); o.noise = num (x["noise"], 0.5f, 0, 1); o.vibrato = num (x["vib"], 0.5f, 0, 1); o.start = num (x["start"], 0.5f, 0, 1);
        o.key = (uint64_t) key | 1u;
    }
    return r;
}

// ---------------------------------------------------------------- on disk
juce::File folder()
{
    auto d = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("syntkiestra").getChildFile ("instruments");
    d.createDirectory(); return d;
}
static juce::File fileFor (const juce::String& name)
{
    auto safe = juce::File::createLegalFileName (name.trim()).trimCharactersAtEnd (". "); if (safe.isEmpty()) safe = "instrument"; return folder().getChildFile (safe + kExt);
}
juce::var list()
{
    juce::Array<juce::var> a;
    for (const auto& e : juce::RangedDirectoryIterator (folder(), true, juce::String ("*") + kExt, juce::File::findFiles))
    {
        if (e.getFile().getSize() > 1024 * 1024) continue;
        auto v = juce::JSON::parse (e.getFile().loadFileAsString()); if (! v.isObject() || ! v["slot"].isObject()) continue;
        if (v["name"].toString().trim().isEmpty()) v.getDynamicObject()->setProperty ("name", e.getFile().getFileNameWithoutExtension());
        a.add (v);
    }
    return a;
}
bool save (const juce::String& name, const juce::var& instrument)
{
    if (! instrument.isObject() || name.trim().isEmpty()) return false;
    auto copy = juce::JSON::parse (juce::JSON::toString (instrument, true)); auto* o = copy.getDynamicObject(); if (o == nullptr) return false;
    o->setProperty ("name", name.trim()); o->setProperty ("format", "syntkiestra instrument 1"); o->setProperty ("version", JucePlugin_VersionString);
    const auto f = fileFor (name), tmp = f.getSiblingFile (f.getFileName() + ".tmp");
    return tmp.replaceWithText (juce::JSON::toString (copy, false)) && tmp.moveFileTo (f);
}
bool remove (const juce::String& name) { const auto f = fileFor (name); return f.existsAsFile() && (f.moveToTrash() || f.deleteFile()); }
void reveal (const juce::String& name) { const auto f = fileFor (name); if (name.isNotEmpty() && f.existsAsFile()) f.revealToUser(); else folder().startAsProcess(); }

// ---------------------------------------------------------------- listening
bool Teacher::add (double sampleRate, const juce::String& base64, int level)
{
    if (isThreadRunning() || clips.size() >= 64 || sampleRate < 8000.0 || sampleRate > 400000.0) return false;
    juce::MemoryOutputStream m; if (! juce::Base64::convertFromBase64 (m, base64)) return false;
    const auto n = m.getDataSize() / 2; if (n < 1000 || n > 48000u * 95u * 5u) return false;
    learn::Clip c; c.sr = sampleRate; c.level = juce::jlimit (-1, 2, level); c.x.resize (n); const auto* b = static_cast<const juce::uint8*> (m.getData());
    for (size_t i = 0; i < n; ++i) c.x[i] = (float) (juce::int16) juce::ByteOrder::littleEndianShort (b + 2 * i) / 32768.0f;
    clips.push_back (std::move (c)); return true;
}
void Teacher::run (int as, Done done) { cancel(); kind = juce::jlimit (0, 4, as); finished = std::move (done); stop.store (false); amount.store (0.0f); startThread(); }
void Teacher::run()
{
    const auto r = learn::learn (clips, kind, &amount, &stop);
    if (stop.load()) return;
    std::vector<std::shared_ptr<const std::vector<float>>> fresh; juce::Array<juce::var> keys;
    for (const auto& h : r.heard) { fresh.push_back (std::make_shared<const std::vector<float>> (h.x)); keys.add (juce::Array<juce::var> { (double) h.midi, (double) h.dyn }); }
    auto* o = new juce::DynamicObject(); o->setProperty ("ok", r.ok); o->setProperty ("error", juce::String (r.error));
    if (r.ok)
    {
        o->setProperty ("inst", toVar (r.inst)); o->setProperty ("notes", r.notes); o->setProperty ("lowest", (double) r.lowest); o->setProperty ("highest", (double) r.highest);
        o->setProperty ("vibCents", (double) r.vibCents); o->setProperty ("vibHz", (double) r.vibHz); o->setProperty ("airDb", (double) r.airDb); o->setProperty ("attackMs", (double) r.attackMs);
        o->setProperty ("decayS", (double) r.decayS); o->setProperty ("range", (double) r.range); o->setProperty ("soft", r.soft); o->setProperty ("medium", r.medium); o->setProperty ("loud", r.loud); o->setProperty ("guessed", r.guessed);
        juce::Array<juce::var> m; for (const auto& s : r.remarks) m.add (juce::String (s)); o->setProperty ("remarks", m);
    }
    o->setProperty ("heard", keys);
    { const juce::ScopedLock sl (heardLock); heard = std::move (fresh); }
    juce::MessageManager::callAsync ([cb = finished, v = juce::var (o)] { if (cb != nullptr) cb (v); });
}
} // namespace workshop
