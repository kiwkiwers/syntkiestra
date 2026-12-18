#include "PluginProcessor.h"
#include "PluginEditor.h"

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
    auto arr = [&] (const char* key, auto fn)
    {
        if (auto* a = v[key].getArray())
            for (int i = 0; i < juce::jmin (7, a->size()); ++i) fn (i, (*a)[i]);
    };
    arr ("pan", [&] (int i, const juce::var& x) { s.pan[i] = juce::jlimit (-1.0f, 1.0f, num (x, s.pan[i])); });
    arr ("depth", [&] (int i, const juce::var& x) { s.depth[i] = juce::jlimit (0.0f, 1.0f, num (x, s.depth[i])); });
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
    s.slideTarget = i ("slide", 0, 0, 3);
    s.pressTarget = i ("press", 0, 0, 3);
    s.quality = i ("quality", 1, 0, 2);
    s.playerLimit = i ("limit", 48, 16, 64);
    s.a4 = juce::jlimit (415.0f, 466.0f, num (v["tune"], 440.0f));
    s.safeLimiter = v.hasProperty ("safe") ? (bool) v["safe"] : true;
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
            if (route.src != sk::SRC_NONE && route.dest >= 0) r.r[r.n++] = route;
        }
    return r;
}
} // namespace

SyntkiestraProcessor::SyntkiestraProcessor()
    : AudioProcessor (BusesProperties().withOutput ("output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, &undoManager, "syntkiestra", createLayout()),
      extra (new juce::DynamicObject())
{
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
    engine.prepare (sampleRate, samplesPerBlock);
    pushExtraToEngine();
    setLatencySamples (0);
}

bool SyntkiestraProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void SyntkiestraProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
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
                params[(size_t) mapped]->setValueNotifyingHost (d2 / 127.0f);
                continue;
            }
        }
        if ((int) events.size() < (int) events.capacity())
        {
            sk::MidiEvent e; e.pos = juce::jlimit (0, juce::jmax (0, n - 1), meta.samplePosition); e.status = status; e.d1 = d1; e.d2 = d2;
            events.push_back (e);
        }
    }
    midi.clear();

    auto* L = buffer.getWritePointer (0);
    if (buffer.getNumChannels() >= 2)
    {
        auto* R = buffer.getWritePointer (1);
        engine.process (L, R, n, events.data(), (int) events.size());
        for (int c = 2; c < buffer.getNumChannels(); ++c) buffer.clear (c, 0, n);
    }
    else
    {
        // mono output: render stereo into a scratch buffer and fold down
        float scratch[512];
        int done = 0;
        size_t e0 = 0;
        while (done < n)
        {
            const int m = juce::jmin (256, n - done);
            sk::MidiEvent part[256]; int np = 0;
            while (e0 < events.size() && events[e0].pos < done + m) { auto e = events[e0++]; e.pos -= done; if (np < 256) part[np++] = e; }
            engine.process (scratch, scratch + 256, m, part, np);
            for (int i = 0; i < m; ++i) L[done + i] = 0.5f * (scratch[i] + scratch[256 + i]);
            done += m;
        }
    }
}

juce::AudioProcessorEditor* SyntkiestraProcessor::createEditor() { return new SyntkiestraEditor (*this); }

// ---------------------------------------------------------------- extra state
void SyntkiestraProcessor::setExtra (const juce::String& key, const juce::var& value)
{
    {
        const juce::ScopedLock sl (extraLock);
        if (auto* o = extra.getDynamicObject()) o->setProperty (key, value);
    }
    if (key == "stage") engine.pushStage (toStage (value));
    else if (key == "settings") engine.pushSettings (toSettings (value));
    else if (key == "routes") engine.pushRoutes (toRoutes (value));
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
    for (auto key : { "stage", "settings", "routes", "midimap" })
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
    tree.removeProperty ("extra", nullptr);
    tree.removeProperty ("version", nullptr);
    apvts.replaceState (tree);
    auto parsed = juce::JSON::parse (extraText);
    {
        const juce::ScopedLock sl (extraLock);
        extra = parsed.isObject() ? parsed : juce::var (new juce::DynamicObject());
    }
    pushExtraToEngine();
    ++stateVersion;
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

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new SyntkiestraProcessor(); }
