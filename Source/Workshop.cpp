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
constexpr int kPluckFields = (int) (sizeof (pluck::Def) / sizeof (float));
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
            else p.id = (int) num (q, world::SOLO_VIOLIN, 1, world::OWN1 - 1);
            return p;
        };
        o.on = true; o.source = part ("src"); o.body = part ("body"); o.habits = part ("hab");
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
bool Teacher::add (double sampleRate, const juce::String& base64)
{
    if (isThreadRunning() || clips.size() >= 64 || sampleRate < 8000.0 || sampleRate > 400000.0) return false;
    juce::MemoryOutputStream m; if (! juce::Base64::convertFromBase64 (m, base64)) return false;
    const auto n = m.getDataSize() / 2; if (n < 1000 || n > 48000u * 95u * 5u) return false;
    learn::Clip c; c.sr = sampleRate; c.x.resize (n); const auto* b = static_cast<const juce::uint8*> (m.getData());
    for (size_t i = 0; i < n; ++i) c.x[i] = (float) (juce::int16) juce::ByteOrder::littleEndianShort (b + 2 * i) / 32768.0f;
    clips.push_back (std::move (c)); return true;
}
void Teacher::run (int as, Done done) { cancel(); kind = juce::jlimit (0, 4, as); finished = std::move (done); stop.store (false); amount.store (0.0f); startThread(); }
void Teacher::run()
{
    const auto r = learn::learn (clips, kind, &amount, &stop);
    if (stop.load()) return;
    auto* o = new juce::DynamicObject(); o->setProperty ("ok", r.ok); o->setProperty ("error", juce::String (r.error));
    if (r.ok)
    {
        o->setProperty ("inst", toVar (r.inst)); o->setProperty ("notes", r.notes); o->setProperty ("lowest", (double) r.lowest); o->setProperty ("highest", (double) r.highest);
        o->setProperty ("vibCents", (double) r.vibCents); o->setProperty ("vibHz", (double) r.vibHz); o->setProperty ("airDb", (double) r.airDb); o->setProperty ("attackMs", (double) r.attackMs);
        o->setProperty ("decayS", (double) r.decayS); o->setProperty ("range", (double) r.range); o->setProperty ("guessed", r.guessed);
        juce::Array<juce::var> m; for (const auto& s : r.remarks) m.add (juce::String (s)); o->setProperty ("remarks", m);
    }
    juce::MessageManager::callAsync ([cb = finished, v = juce::var (o)] { if (cb != nullptr) cb (v); });
}
} // namespace workshop
