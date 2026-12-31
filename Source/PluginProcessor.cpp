#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Workshop.h"
#include "engine/Arranger.h"

namespace
{
juce::String lower (const std::string& s) { return juce::String (s).toLowerCase(); }

float num (const juce::var& v, float def)
{
    if (v.isDouble() || v.isInt() || v.isInt64() || v.isBool()) return (float) (double) v;
    return def;
}

sk::StageLayout toStage (const juce::var& v)
{
    sk::StageLayout s;
    if (! v.isObject()) return s;
    // 1.1 sessions have seven sections: the old brass entry goes to all three brass sections
    auto arr = [&] (const char* key, auto fn)
    {
        if (auto* a = v[key].getArray())
        {
            for (int i = 0; i < juce::jmin (sk::kNumSections, a->size()); ++i) fn (i, (*a)[i]);
            if (a->size() == 7) { fn (sk::TP, (*a)[6]); fn (sk::LB, (*a)[6]); }
        }
    };
    const sk::StageLayout def;
    const bool old = v["pan"].isArray() && v["pan"].getArray()->size() == 7;
    arr ("pan", [&] (int i, const juce::var& x) { s.pan[i] = juce::jlimit (-1.0f, 1.0f, num (x, s.pan[i])); });
    arr ("depth", [&] (int i, const juce::var& x) { s.depth[i] = juce::jlimit (0.0f, 1.0f, num (x, s.depth[i])); });
    if (old) for (int i : { (int) sk::TP, (int) sk::LB }) { s.pan[i] = def.pan[i]; s.depth[i] = def.depth[i]; }   // seats for the new sections
    arr ("mute", [&] (int i, const juce::var& x) { s.mute[i] = (bool) x ? 1 : 0; });
    arr ("solo", [&] (int i, const juce::var& x) { s.solo[i] = (bool) x ? 1 : 0; });
    s.listenerX = juce::jlimit (-1.0f, 1.0f, num (v["lx"], 0.0f));
    s.listenerY = juce::jlimit (0.0f, 1.0f, num (v["ly"], 1.0f));
    return s;
}

sk::Settings toSettings (const juce::var& v)
{
    sk::Settings s;
    if (! v.isObject()) return s;
    auto i = [&] (const char* key, int def, int lo, int hi) { return juce::jlimit (lo, hi, (int) num (v[key], (float) def)); };
    s.midiChannel = i ("chan", 0, 0, 16);
    s.pbRange = i ("pb", 2, 1, 48);
    s.dynSource = i ("dynsrc", 0, 0, 3);
    s.velCurve = i ("velc", 1, 0, 2);
    s.mpe = i ("mpe", 0, 0, 2);
    s.mpeBend = i ("mpebend", 48, 1, 96);
    s.slideTarget = i ("slide", 0, 0, 4);
    s.pressTarget = i ("press", 0, 0, 3);
    s.quality = i ("quality", 1, 0, 2);
    s.playerLimit = i ("limit", 64, 16, 64);
    s.a4 = juce::jlimit (415.0f, 466.0f, num (v["tune"], 440.0f));
    s.safeLimiter = v.hasProperty ("safe") ? (bool) v["safe"] : true;
    s.keyswitchStart = v.hasProperty ("ks") ? juce::jlimit (-1, 127 - (sk::tech::kKeyswitches + 6), (int) num (v["ks"], 12.0f)) : 12;
    s.keyswitchCc = v.hasProperty ("kscc") ? juce::jlimit (-1, 119, (int) num (v["kscc"], -1.0f)) : -1;
    s.outputs = i ("outs", 0, 0, 2);
    s.readAhead = i ("ahead", 1, 0, 3);
    return s;
}

sk::Routes toRoutes (const juce::var& v)
{
    sk::Routes r;
    if (auto* a = v.getArray())
        for (const auto& x : *a)
        {
            if (r.n >= sk::kMaxRoutes) break;
            sk::Route route;
            route.src = sk::srcFromId (x["src"].toString().toRawUTF8());
            route.dest = sk::paramIndex (x["dest"].toString().toStdString());
            route.depth = juce::jlimit (-1.0f, 1.0f, num (x["depth"], 0.0f));
            route.via = sk::srcFromId (x["via"].toString().toRawUTF8());
            route.curve = juce::jlimit (-1.0f, 1.0f, num (x["curve"], 0.0f));
            route.way = juce::jlimit (0, 2, (int) num (x["way"], 0.0f));
            route.off = (bool) x["off"];
            if (route.src != sk::SRC_NONE && route.dest >= 0) r.r[r.n++] = route;
        }
    return r;
}
// waves drawn by hand: for every LFO null or [[x, y, bend], ...] from left to right
sk::Curves toCurves (const juce::var& v)
{
    sk::Curves c;
    if (auto* a = v.getArray())
        for (int l = 0; l < juce::jmin (sk::kLfos, a->size()); ++l)
            if (auto* p = (*a)[l].getArray())
            {
                auto& o = c.c[l]; float before = 0.0f;
                for (const auto& q : *p)
                {
                    if (o.n >= 32) break;
                    before = o.x[o.n] = juce::jlimit (before, 1.0f, num (q[0], 0.0f)); o.y[o.n] = juce::jlimit (-1.0f, 1.0f, num (q[1], 0.0f)); o.bend[o.n] = juce::jlimit (-1.0f, 1.0f, num (q[2], 0.0f)); ++o.n;
                }
                if (o.n > 0) { o.x[0] = 0.0f; o.x[o.n - 1] = 1.0f; }
            }
    return c;
}
// drawn figures: {"steps": [16-bit masks per section], "accents": [...]}
sk::FigurePatterns toFigures (const juce::var& v)
{
    sk::FigurePatterns f {};
    for (int s = 0; s < sk::kNumSections; ++s) { f.steps[s] = 0b0101010101010101; f.accents[s] = 0b0000000100000001; }
    auto read = [&] (const char* key, uint16_t* dst)
    {
        if (auto* a = v[key].getArray())
            for (int s = 0; s < juce::jmin (sk::kNumSections, a->size()); ++s) dst[s] = (uint16_t) ((int) num ((*a)[s], (float) dst[s]) & 0xffff);
    };
    if (v.isObject()) { read ("steps", f.steps); read ("accents", f.accents); }
    return f;
}

// the notes of a Scala file: {"name": "...", "cents": [...]}
sk::tuning::Scale toScale (const juce::var& v)
{
    sk::tuning::Scale s {};
    if (auto* a = v["cents"].getArray())
        for (const auto& c : *a)
        {
            const float x = num (c, -1.0f);
            if (s.n >= sk::tuning::kScaleMax || ! std::isfinite (x) || std::fabs (x) > 20000.0f) return {};
            s.cents[s.n++] = x;
        }
    if (s.n > 0 && s.cents[s.n - 1] < 1.0f) return {};   // the last note is the octave, or whatever repeats
    return s;
}

// the other preset of the A/B morph: {"<param id>": value, ...}
sk::MorphTarget toMorph (const juce::var& v)
{
    sk::MorphTarget m {};
    const auto& defs = sk::paramDefs();
    for (int i = 0; i < sk::NUM_PARAMS; ++i) m.v[i] = defs[(size_t) i].def;
    if (auto* o = v.getDynamicObject())
        for (const auto& p : o->getProperties())
        {
            const int idx = sk::paramIndex (p.name.toString().toStdString());
            if (idx < 0) continue;
            const auto& d = defs[(size_t) idx];
            const float hi = d.isChoice ? (float) d.choices.size() - 1.0f : 1.0f;
            m.v[idx] = juce::jlimit (0.0f, hi, num (p.value, d.def));
            m.valid = true;
        }
    return m;
}

// 1.1 had one brass section: its settings go to horns, trumpets and low brass alike
void migrateBrass (juce::ValueTree& tree)
{
    auto find = [&] (const juce::String& id)
    {
        for (int c = 0; c < tree.getNumChildren(); ++c)
            if (tree.getChild (c).getProperty ("id").toString() == id) return tree.getChild (c);
        return juce::ValueTree();
    };
    for (auto prefix : { "t_", "ta_", "tp_", "tr_", "tm_", "fig_", "fdiv_", "flen_", "fshift_", "lv_" })
    {
        const auto src = find (juce::String (prefix) + "br");
        if (! src.isValid()) continue;
        for (auto dst : { "tp", "lb" })
            if (! find (juce::String (prefix) + dst).isValid())
            {
                auto copy = src.createCopy();
                copy.setProperty ("id", juce::String (prefix) + dst, nullptr);
                tree.appendChild (copy, nullptr);
            }
    }
}
} // namespace

SyntkiestraProcessor::SyntkiestraProcessor()
    : AudioProcessor (BusesProperties()
                          .withOutput ("output", juce::AudioChannelSet::stereo(), true)
                          // section outputs are active from the start: some hosts only offer buses that are.
                          // They stay silent until outputs are switched on in settings.
                          .withOutput ("violins i", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("violins ii", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("violas", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("celli", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("basses", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("woodwinds", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("horns", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("trumpets", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("low brass", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("soloist", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, &undoManager, "syntkiestra", createLayout()),
      extra (new juce::DynamicObject())
{
    ccLast.fill (-1);
    const auto& defs = sk::paramDefs();
    for (const auto& d : defs)
    {
        raw.push_back (apvts.getRawParameterValue (d.id));
        params.push_back (apvts.getParameter (d.id));
    }
    clearMidiMap();
    events.reserve (4096);
}

juce::AudioProcessorValueTreeState::ParameterLayout SyntkiestraProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    const auto& defs = sk::paramDefs();
    for (int i = 0; i < (int) defs.size(); ++i)
    {
        const auto& d = defs[(size_t) i];
        if (d.isChoice)
        {
            juce::StringArray choices;
            for (const auto& c : d.choices) choices.add (lower (c));
            layout.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { d.id, 1 }, lower (d.name), choices, (int) d.def));
        }
        else
        {
            auto attrs = juce::AudioParameterFloatAttributes().withStringFromValueFunction (
                [i] (float v, int) { return juce::String (sk::formatParam (i, v)).toLowerCase(); });
            layout.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { d.id, 1 }, lower (d.name),
                                                                    juce::NormalisableRange<float> (0.0f, 1.0f), d.def, attrs));
        }
    }
    return layout;
}

void SyntkiestraProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    engine.setOffline (isNonRealtime());
    engine.prepare (sampleRate, samplesPerBlock);
    monoScratch.setSize (2, juce::jmax (1, samplesPerBlock), false, true, true);
    pushExtraToEngine();
    updateLatency();
}

// Reading ahead delays everything; the host is told, and plays the rest of the project later to match.
void SyntkiestraProcessor::updateLatency()
{
    const auto sr = getSampleRate();
    setLatencySamples (sr > 0.0 ? sk::Engine::latencyFor (toSettings (getExtra ("settings")).readAhead, sr) : 0);
}

bool SyntkiestraProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    if (layouts.inputBuses.size() > 0)
        for (const auto& in : layouts.inputBuses) if (! in.isDisabled()) return false;
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono()) return false;
    for (int b = 1; b < layouts.outputBuses.size(); ++b)
    {
        const auto& aux = layouts.outputBuses.getReference (b);
        if (! aux.isDisabled() && aux != juce::AudioChannelSet::stereo()) return false;
    }
    return true;
}

void SyntkiestraProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    engine.setOffline (isNonRealtime());   // exports and freezes: best quality, and the same every time
    for (size_t i = 0; i < raw.size(); ++i) engine.setParam ((int) i, raw[i]->load (std::memory_order_relaxed));

    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            engine.setTransport (pos->getBpm().orFallback (120.0), pos->getPpqPosition().orFallback (0.0), pos->getIsPlaying());

    events.clear();
    for (const auto meta : midi)
    {
        if (meta.numBytes < 1 || meta.numBytes > 3) continue;
        const auto* d = meta.data;
        const uint8_t status = d[0];
        if (status < 0x80 || status >= 0xF0) continue;
        const uint8_t d1 = meta.numBytes > 1 ? d[1] : 0, d2 = meta.numBytes > 2 ? d[2] : 0;
        if ((status & 0xF0) == 0xB0 && d1 < 120)
        {
            const int lp = learnParam.load();
            if (lp >= 0 && d1 != 64 && d1 != 6 && d1 != 100 && d1 != 101)
            {
                for (auto& m : ccMap) if (m.load() == lp) m.store (-1);
                ccMap[d1].store (lp);
                learnParam.store (-1);
                learnedParam.store (lp); learnedCc.store (d1);
            }
            const int mapped = ccMap[d1].load();
            if (mapped >= 0 && mapped < (int) params.size())
            {
                auto* p = params[(size_t) mapped]; float to = d2 / 127.0f;
                if (mapped == sk::OPEN)
                {   // a wheel that stands somewhere else doesn't pull the fader over: the fader moves along with it, and the two meet
                    const float now = p->getValue(), was = ccLast[d1] < 0 ? to : (float) ccLast[d1] / 127.0f;
                    if (std::abs (now - was) > 0.02f) to = to > was ? now + (to - was) * (1.0f - now) / juce::jmax (0.01f, 1.0f - was) : to < was ? now - (was - to) * now / juce::jmax (0.01f, was) : now;
                    to = juce::jlimit (0.0f, 1.0f, to);
                }
                ccLast[d1] = d2;
                p->setValueNotifyingHost (to);
                continue;
            }
            ccLast[d1] = d2;
        }
        if ((int) events.size() < (int) events.capacity())
        {
            sk::MidiEvent e; e.pos = juce::jlimit (0, juce::jmax (0, n - 1), meta.samplePosition); e.status = status; e.d1 = d1; e.d2 = d2;
            events.push_back (e);
        }
    }
    midi.clear();

    // outputs: main, then one per section when the host has those buses switched on
    for (int c = 0; c < buffer.getNumChannels(); ++c) buffer.clear (c, 0, n);
    float* outs[2 * sk::kMaxOutputPairs] {};
    auto main = getBusBuffer (buffer, false, 0);
    const bool monoMain = main.getNumChannels() == 1;
    if (monoMain && monoScratch.getNumSamples() < n) monoScratch.setSize (2, n, false, false, true);   // host broke its promise
    if (main.getNumChannels() >= 2) { outs[0] = main.getWritePointer (0); outs[1] = main.getWritePointer (1); }
    else if (monoMain) { outs[0] = monoScratch.getWritePointer (0); outs[1] = monoScratch.getWritePointer (1); }
    for (int b = 1; b < juce::jmin (getBusCount (false), sk::kMaxOutputPairs); ++b)
    {
        auto* bus = getBus (false, b);
        if (bus == nullptr || ! bus->isEnabled()) continue;
        auto aux = getBusBuffer (buffer, false, b);
        if (aux.getNumChannels() >= 2) { outs[2 * b] = aux.getWritePointer (0); outs[2 * b + 1] = aux.getWritePointer (1); }
    }
    if (outs[0] != nullptr)
    {
        engine.process (outs, n, events.data(), (int) events.size());
        addSound (outs[0], outs[1], n);
        if (monoMain)
        {
            auto* M = main.getWritePointer (0);
            for (int i = 0; i < n; ++i) M[i] = 0.5f * (outs[0][i] + outs[1][i]);
        }
    }

    // keyswitches change techniques inside the engine: tell the host, so automation, the
    // interface and the saved session all follow
    sk::ParamRequest rq[32];
    const int nr = engine.takeParamRequests (rq, 32);
    for (int i = 0; i < nr; ++i)
        if (rq[i].index >= 0 && rq[i].index < (int) params.size())
        {
            auto* p = params[(size_t) rq[i].index];
            const float norm = p->convertTo0to1 (rq[i].value);
            if (std::abs (p->getValue() - norm) > 1.0e-6f) p->setValueNotifyingHost (norm);
        }
}

void SyntkiestraProcessor::playSound (std::shared_ptr<const std::vector<float>> s)
{
    {
        const juce::SpinLock::ScopedLockType sl (soundLock);
        if (s == nullptr) soundEnds = true; else { sound.swap (s); soundAt = 0.0; soundG = 1.0f; soundEnds = false; }
    }   // (the old one is let go of here, not on the audio thread)
}
void SyntkiestraProcessor::addSound (float* l, float* r, int n)
{
    const juce::SpinLock::ScopedTryLockType sl (soundLock);
    if (! sl.isLocked() || sound == nullptr || isNonRealtime() || (soundEnds && soundG <= 0.0f)) return;
    const auto& x = *sound; const double step = 48000.0 / juce::jmax (8000.0, getSampleRate()); const float fade = 1.0f / (0.02f * (float) getSampleRate());
    for (int i = 0; i < n; ++i, soundAt += step)
    {
        const auto k = (size_t) soundAt; if (k + 1 >= x.size()) { soundEnds = true; soundG = 0.0f; return; }
        if (soundEnds) { soundG -= fade; if (soundG <= 0.0f) return; }
        const float f = (float) (soundAt - (double) k), y = (x[k] + f * (x[k + 1] - x[k])) * soundG; l[i] += y; r[i] += y;
    }
}
void SyntkiestraProcessor::tryOwn (const juce::var& own) { engine.pushOwn (workshop::toRecipes (own.isObject() ? own : getExtra ("own"))); }

juce::AudioProcessorEditor* SyntkiestraProcessor::createEditor() { return new SyntkiestraEditor (*this); }

// ---------------------------------------------------------------- extra state
void SyntkiestraProcessor::setExtra (const juce::String& key, const juce::var& value)
{
    {
        const juce::ScopedLock sl (extraLock);
        if (auto* o = extra.getDynamicObject()) o->setProperty (key, value);
    }
    if (key == "stage") engine.pushStage (toStage (value));
    else if (key == "settings") { engine.pushSettings (toSettings (value)); updateLatency(); }
    else if (key == "routes") engine.pushRoutes (toRoutes (value));
    else if (key == "curves") engine.pushCurves (toCurves (value));
    else if (key == "figures") engine.pushFigures (toFigures (value));
    else if (key == "morphB") engine.pushMorph (toMorph (value));
    else if (key == "scala") engine.pushScale (toScale (value));
    else if (key == "own") engine.pushOwn (workshop::toRecipes (value));
    else if (key == "midimap")
    {
        clearMidiMap();
        if (auto* o = value.getDynamicObject())
            for (const auto& p : o->getProperties())
            {
                const int cc = p.name.toString().getIntValue();
                const int idx = sk::paramIndex (p.value.toString().toStdString());
                if (cc >= 0 && cc < 128 && idx >= 0) ccMap[(size_t) cc].store (idx);
            }
    }
}

juce::var SyntkiestraProcessor::getExtra (const juce::String& key) const
{
    const juce::ScopedLock sl (extraLock);
    return extra[juce::Identifier (key)];
}

juce::var SyntkiestraProcessor::getAllExtra() const
{
    const juce::ScopedLock sl (extraLock);
    return juce::JSON::parse (juce::JSON::toString (extra, true));
}

void SyntkiestraProcessor::clearMidiMap() { for (auto& m : ccMap) m.store (-1); }

void SyntkiestraProcessor::pushExtraToEngine()
{
    for (auto key : { "stage", "settings", "curves", "routes", "midimap", "figures", "morphB", "scala", "own" })
        setExtra (key, getExtra (key));
}

void SyntkiestraProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = apvts.copyState();
    {
        const juce::ScopedLock sl (extraLock);
        state.setProperty ("extra", juce::JSON::toString (extra, true), nullptr);
    }
    state.setProperty ("version", JucePlugin_VersionString, nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, destData);
}

void SyntkiestraProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (apvts.state.getType())) return;
    auto tree = juce::ValueTree::fromXml (*xml);
    const auto extraText = tree.getProperty ("extra").toString();
    const auto version = tree.getProperty ("version").toString();
    tree.removeProperty ("extra", nullptr);
    tree.removeProperty ("version", nullptr);
    const auto older = [] (const juce::String& v, int major, int minor)
    {
        const auto parts = juce::StringArray::fromTokens (v, ".", "");
        const int a = parts[0].getIntValue(), b = parts[1].getIntValue();
        return a < major || (a == major && b < minor);
    };
    if (version.isEmpty() || older (version, 1, 2)) migrateBrass (tree);
    if (version.isEmpty() || older (version, 1, 3))
    {   // trills in older projects keep their fixed half or whole step
        bool has = false;
        for (int c = 0; c < tree.getNumChildren(); ++c) has = has || tree.getChild (c).getProperty ("id").toString() == "trills";
        if (! has)
        {
            juce::ValueTree t ("PARAM");
            t.setProperty ("id", "trills", nullptr);
            t.setProperty ("value", (float) sk::texture::FIXED, nullptr);
            tree.appendChild (t, nullptr);
        }
    }
    apvts.replaceState (tree);
    auto parsed = juce::JSON::parse (extraText);
    {
        const juce::ScopedLock sl (extraLock);
        extra = parsed.isObject() ? parsed : juce::var (new juce::DynamicObject());
    }
    pushExtraToEngine();
    ++stateVersion;
}

// ---------------------------------------------------------------- the take, as a MIDI file
juce::var SyntkiestraProcessor::takeInfo() const
{
    std::vector<sk::TakeNote> notes ((size_t) sk::Engine::kTakeMax);
    sk::TakeInfo info;
    const int n = engine.readTake (notes.data(), (int) notes.size(), info);
    int count[sk::kNumSections] {}; double end = 0.0;
    for (int i = 0; i < n; ++i) if (notes[(size_t) i].cc == 0) { ++count[notes[(size_t) i].section]; end = std::max (end, notes[(size_t) i].end); }
    auto* o = new juce::DynamicObject();
    juce::Array<juce::var> c; for (int x : count) c.add (x);
    o->setProperty ("notes", c); o->setProperty ("beats", end); o->setProperty ("take", (int) info.take);
    return juce::var (o);
}

// section -1: every section that played, one track each
juce::File SyntkiestraProcessor::writeTake (int section) const
{
    std::vector<sk::TakeNote> notes ((size_t) sk::Engine::kTakeMax);
    sk::TakeInfo info;
    const int n = engine.readTake (notes.data(), (int) notes.size(), info);
    constexpr int ppq = 960;
    juce::MidiFile file;
    file.setTicksPerQuarterNote (ppq);
    juce::MidiMessageSequence tempo;
    tempo.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60.0e6 / std::max (20.0, info.bpm))));
    tempo.addEvent (juce::MidiMessage::timeSignatureMetaEvent (4, 4));
    if (section < 0) file.addTrack (tempo);
    bool any = false;
    const auto tick = [&] (double beat) { return std::max (0.0, std::round ((beat + info.barOffset) * ppq)); };
    for (int s = 0; s < sk::kNumSections; ++s)
    {
        if (section >= 0 && s != section) continue;
        juce::MidiMessageSequence seq; bool has = false;
        if (section >= 0) seq.addSequence (tempo, 0.0);
        seq.addEvent (juce::MidiMessage::textMetaEvent (3, lower (sk::kSections[s].name)));
        for (int i = 0; i < n; ++i)
        {
            const auto& t = notes[(size_t) i];
            if (t.cc == 1) { seq.addEvent (juce::MidiMessage::controllerEvent (1, 1, t.vel).withTimeStamp (tick (t.start))); continue; }
            if (t.section != s) continue;
            has = true;
            const double a = tick (t.start), b = std::max (a + 10.0, tick (t.end));
            seq.addEvent (juce::MidiMessage::noteOn (1, (int) t.note, t.vel).withTimeStamp (a));
            seq.addEvent (juce::MidiMessage::noteOff (1, (int) t.note).withTimeStamp (b));
        }
        if (! has) continue;
        any = true; seq.sort(); seq.updateMatchedPairs(); file.addTrack (seq);
    }
    if (! any) return {};
    const auto dir = presetFolder().getParentDirectory().getChildFile ("midi");
    dir.createDirectory();
    const auto name = "take " + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S") + (section >= 0 ? " " + lower (sk::kSections[section].name) : juce::String()) + ".mid";
    auto f = dir.getChildFile (name);
    f.deleteFile();
    if (auto out = f.createOutputStream()) { if (! file.writeTo (*out, section >= 0 ? 0 : 1)) return {}; }
    else return {};
    return f;
}

// ---------------------------------------------------------------- shared store
static juce::CriticalSection& storeLock() { static juce::CriticalSection cs; return cs; }

juce::File SyntkiestraProcessor::storeFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("syntkiestra").getChildFile ("store.json");
}

juce::var SyntkiestraProcessor::readStore()
{
    const juce::ScopedLock sl (storeLock());
    auto f = storeFile();
    if (! f.existsAsFile()) return juce::var (new juce::DynamicObject());
    auto v = juce::JSON::parse (f.loadFileAsString());
    return v.isObject() ? v : juce::var (new juce::DynamicObject());
}

void SyntkiestraProcessor::writeStore (const juce::var& store)
{
    if (! store.isObject()) return;
    const juce::ScopedLock sl (storeLock());
    auto f = storeFile();
    f.getParentDirectory().createDirectory();
    auto tmp = f.getSiblingFile ("store.json.tmp");
    if (tmp.replaceWithText (juce::JSON::toString (store, false))) tmp.moveFileTo (f);
}

// ---------------------------------------------------------------- preset files
juce::File SyntkiestraProcessor::presetFolder()
{
    auto d = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("syntkiestra").getChildFile ("presets");
    d.createDirectory();
    return d;
}

juce::File SyntkiestraProcessor::presetFile (const juce::String& name)
{
    auto safe = juce::File::createLegalFileName (name.trim()).trimCharactersAtEnd (". ");
    if (safe.isEmpty()) safe = "preset";
    return presetFolder().getChildFile (safe + kPresetExt);
}

juce::var SyntkiestraProcessor::readPresetFile (const juce::File& f)
{
    if (f.getSize() > 1024 * 1024) return {};
    auto v = juce::JSON::parse (f.loadFileAsString());
    if (! v.isObject() || ! v["v"].isObject()) return {};
    if (v["name"].toString().trim().isEmpty()) v.getDynamicObject()->setProperty ("name", f.getFileNameWithoutExtension());
    return v;
}

juce::var SyntkiestraProcessor::listPresets()
{
    juce::Array<juce::var> list;
    for (const auto& entry : juce::RangedDirectoryIterator (presetFolder(), true, juce::String ("*") + kPresetExt, juce::File::findFiles))
    {
        auto v = readPresetFile (entry.getFile());
        if (! v.isObject()) continue;
        v.getDynamicObject()->setProperty ("file", entry.getFile().getFileName());
        v.getDynamicObject()->setProperty ("modified", entry.getModificationTime().toMilliseconds());
        list.add (v);
    }
    return list;
}

bool SyntkiestraProcessor::savePreset (const juce::String& name, const juce::var& preset)
{
    if (! preset.isObject() || name.trim().isEmpty()) return false;
    auto copy = juce::JSON::parse (juce::JSON::toString (preset, true));
    if (auto* o = copy.getDynamicObject())
    {
        o->setProperty ("name", name.trim());
        o->setProperty ("format", "syntkiestra preset 1");
        o->setProperty ("version", JucePlugin_VersionString);
        o->removeProperty ("file"); o->removeProperty ("modified"); o->removeProperty ("user"); o->removeProperty ("cat");
    }
    const auto f = presetFile (name);
    const auto tmp = f.getSiblingFile (f.getFileName() + ".tmp");
    return tmp.replaceWithText (juce::JSON::toString (copy, false)) && tmp.moveFileTo (f);
}

bool SyntkiestraProcessor::deletePreset (const juce::String& name)
{
    const auto f = presetFile (name);
    return f.existsAsFile() && (f.moveToTrash() || f.deleteFile());
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SyntkiestraProcessor(); }
