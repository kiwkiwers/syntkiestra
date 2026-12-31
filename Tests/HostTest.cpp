// Loads the built VST3 like a DAW would: instantiate, play MIDI, check the audio on every
// output, keyswitches, save and restore state, and a session saved by version 1.0.
// Run: syntkiestra_host_test <path to syntkiestra.vst3>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

namespace
{
int failures = 0;
void check (bool ok, const char* what)
{
    std::printf ("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (! ok) ++failures;
}
double db (double x) { return 10.0 * std::log10 (x + 1.0e-20); }

// A hosted VST3's state is the host wrapper's XML, with the plugin's own data as base64 in "IComponent".
std::unique_ptr<juce::XmlElement> pluginState (const juce::MemoryBlock& outer)
{
    auto head = juce::AudioProcessor::getXmlFromBinary (outer.getData(), (int) outer.getSize());
    if (head == nullptr) return {};
    auto* c = head->getChildByName ("IComponent");
    if (c == nullptr) return {};
    juce::MemoryBlock mem;
    if (! mem.fromBase64Encoding (c->getAllSubText())) return {};
    return juce::AudioProcessor::getXmlFromBinary (mem.getData(), (int) mem.getSize());
}
juce::MemoryBlock withPluginState (const juce::MemoryBlock& outer, const juce::XmlElement& inner)
{
    auto head = juce::AudioProcessor::getXmlFromBinary (outer.getData(), (int) outer.getSize());
    juce::MemoryBlock pb;
    juce::AudioProcessor::copyXmlToBinary (inner, pb);
    auto* c = head->getChildByName ("IComponent");
    c->deleteAllTextElements();
    c->addTextElement (pb.toBase64Encoding());
    juce::MemoryBlock out;
    juce::AudioProcessor::copyXmlToBinary (*head, out);
    return out;
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc < 2) { std::printf ("usage: host_test <plugin.vst3>\n"); return 2; }
    juce::VST3PluginFormat fmt;
    juce::OwnedArray<juce::PluginDescription> found;
    fmt.findAllTypesForFile (found, argv[1]);
    if (found.isEmpty()) { std::printf ("FAIL: no plugin found\n"); return 1; }
    std::printf ("found: %s %s by %s, instrument=%d, inputs=%d outputs=%d\n", found[0]->name.toRawUTF8(), found[0]->version.toRawUTF8(),
                 found[0]->manufacturerName.toRawUTF8(), (int) found[0]->isInstrument, found[0]->numInputChannels, found[0]->numOutputChannels);
    juce::String err;
    auto plugin = fmt.createInstanceFromDescription (*found[0], 48000.0, 512, err);
    if (plugin == nullptr) { std::printf ("FAIL: %s\n", err.toRawUTF8()); return 1; }

    std::printf ("output buses:");
    for (int b = 0; b < plugin->getBusCount (false); ++b)
        std::printf (" %s(%d%s)", plugin->getBus (false, b)->getName().toRawUTF8(), plugin->getBus (false, b)->getNumberOfChannels(),
                     plugin->getBus (false, b)->isEnabled() ? "" : ", off");
    std::printf ("\nparameters: %d, latency: %d, tail: %.1f s\n", plugin->getParameters().size(), plugin->getLatencySamples(), plugin->getTailLengthSeconds());
    check (plugin->getBusCount (false) == 11, "eleven output buses: main and one per section");
    plugin->enableAllBuses();
    const int outCh = plugin->getTotalNumOutputChannels();
    check (outCh == 22, "all buses on gives twenty-two channels");
    plugin->prepareToPlay (48000.0, 512);

    auto findParam = [&] (const juce::String& name) -> juce::AudioProcessorParameter*
    {
        for (auto* p : plugin->getParameters()) if (p->getName (64) == name) return p;
        return nullptr;
    };
    auto setText = [&] (const char* name, const char* text)
    {
        if (auto* p = findParam (name)) { p->setValueNotifyingHost (p->getValueForText (text)); return p->getCurrentValueAsText(); }
        return juce::String ("(missing)");
    };
    std::printf ("size -> %s\n", setText ("size", "90%").toRawUTF8());
    if (auto* p = findParam ("size")) p->setValueNotifyingHost (0.9f);
    std::printf ("violins i technique -> %s\n", setText ("violins i technique", "tremolo").toRawUTF8());
    std::printf ("violins i figure -> %s\n", setText ("violins i figure", "pulse").toRawUTF8());

    juce::AudioBuffer<float> buf (outCh, 512);
    auto play = [&] (double seconds, std::function<void (int, juce::MidiBuffer&)> midiAt, double* rmsOut)
    {
        int bad = 0;
        for (int c = 0; c < 10; ++c) rmsOut[c] = 0.0;
        const int blocks = (int) (48000.0 * seconds / 512);
        for (int b = 0; b < blocks; ++b)
        {
            juce::MidiBuffer midi;
            midiAt (b, midi);
            buf.clear();
            plugin->processBlock (buf, midi);
            for (int c = 0; c < outCh; ++c)
                for (int i = 0; i < 512; ++i)
                {
                    const float x = buf.getSample (c, i);
                    if (! std::isfinite (x) || std::abs (x) > 1.0f) ++bad;
                    rmsOut[c / 2] += x * x;
                }
        }
        for (int c = 0; c < 10; ++c) rmsOut[c] /= blocks * 512.0 * 2.0;
        return bad;
    };
    auto chord = [] (int b, juce::MidiBuffer& m)
    {
        if (b == 5) for (int note : { 48, 55, 64, 67 }) m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 17);
        if (b == 40) m.addEvent (juce::MidiMessage::controllerEvent (1, 1, 110), 0);
        if (b == 200) for (int note : { 48, 55, 64, 67 }) m.addEvent (juce::MidiMessage::noteOff (1, note), 3);
    };

    std::printf ("main output only:\n");
    double rms[10];
    auto printRms = [&]
    {
        std::printf ("  rms main %.1f | sections", db (rms[0]));
        for (int c = 1; c < 10; ++c) std::printf (" %.0f", db (rms[c]));
        std::printf (" dBFS\n");
    };
    int bad = play (5.0, chord, rms);
    printRms();
    check (bad == 0, "no bad samples");
    check (db (rms[0]) > -45.0, "main output plays");
    double sections = 0.0; for (int c = 1; c < 10; ++c) sections += rms[c];
    check (sections == 0.0, "section outputs silent until switched on");

    // keyswitch: the slot at C-1 + 3 is pizzicato; the host parameter must follow
    std::printf ("keyswitch:\n");
    play (0.5, [] (int b, juce::MidiBuffer& m) { if (b == 2) { m.addEvent (juce::MidiMessage::noteOn (1, 15, (juce::uint8) 100), 0); m.addEvent (juce::MidiMessage::noteOff (1, 15), 100); } }, rms);
    const auto tech = findParam ("violins i technique")->getCurrentValueAsText();
    std::printf ("  violins i technique is now %s\n", tech.toRawUTF8());
    check (tech == "pizzicato", "keyswitch changes the host parameter");

    // chord-motion keyswitches follow the nine technique keys: C-1 + 9 + 4 is glide for every section
    play (0.5, [] (int b, juce::MidiBuffer& m) { if (b == 2) { m.addEvent (juce::MidiMessage::noteOn (1, 12 + 9 + 4, (juce::uint8) 100), 0); m.addEvent (juce::MidiMessage::noteOff (1, 12 + 9 + 4), 100); } }, rms);
    {
        const auto v1 = findParam ("violins i chord motion"), lb = findParam ("low brass chord motion");
        const auto t1 = v1 != nullptr ? v1->getCurrentValueAsText() : juce::String ("missing");
        const auto t2 = lb != nullptr ? lb->getCurrentValueAsText() : juce::String ("missing");
        std::printf ("  chord motion is now %s (violins i), %s (low brass); technique still %s\n", t1.toRawUTF8(), t2.toRawUTF8(),
                     findParam ("violins i technique")->getCurrentValueAsText().toRawUTF8());
        check (t1 == "glide" && t2 == "glide", "chord-motion keyswitch sets every section");
        check (findParam ("violins i technique")->getCurrentValueAsText() == "pizzicato", "chord-motion keyswitch leaves the technique alone");
    }

    // the open fader: whoever moves it takes over from the players' own clocks, and the host is told
    {
        auto *open = findParam ("open"), *by = findParam ("open moves"); auto idle = [&] { play (0.2, [] (int, juce::MidiBuffer&) {}, rms); };
        check (open != nullptr && by != nullptr && by->getCurrentValueAsText() == "by itself", "everybody keeps their own time at first");
        idle(); open->setValueNotifyingHost (0.4f); idle(); check (by->getCurrentValueAsText() == "by hand", "moving the open fader takes over");
        by->setValueNotifyingHost (0.0f); open->setValueNotifyingHost (0.0f); idle(); check (by->getCurrentValueAsText() == "by itself", "and it can be given back");
    }

    // links with all their finer points and a drawn wave, through the saved state, the way the interface keeps them
    {
        juce::MemoryBlock was; plugin->getStateInformation (was); auto x = pluginState (was); check (x != nullptr, "state is readable xml");
        const auto play1 = [&] (const juce::String& links)
        {
            auto e = juce::JSON::parse (x->getStringAttribute ("extra")); if (! e.isObject()) e = juce::var (new juce::DynamicObject());
            e.getDynamicObject()->setProperty ("routes", juce::JSON::parse (links)); e.getDynamicObject()->setProperty ("curves", juce::JSON::parse ("[null,[[0,1,0.5],[0.5,-1,0],[1,1,0]],null,null]"));
            juce::XmlElement y (*x); y.setAttribute ("extra", juce::JSON::toString (e, true)); const auto s = withPluginState (was, y); plugin->setStateInformation (s.getData(), (int) s.getSize());
            juce::MemoryBlock now; plugin->getStateInformation (now); auto z = pluginState (now); const auto back = juce::JSON::parse (z->getStringAttribute ("extra"));
            play (1.0, [] (int b, juce::MidiBuffer& m) { if (b == 0) m.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 90), 0); if (b == 60) m.addEvent (juce::MidiMessage::noteOff (1, 60), 0); }, rms);
            return std::make_pair (db (rms[0]), back["routes"].size());
        };
        const auto plain = play1 ("[]"), quiet = play1 ("[{\"src\":\"chair\",\"dest\":\"macro4\",\"depth\":0.2},{\"src\":\"expression\",\"dest\":\"volume\",\"depth\":-0.4,\"curve\":0.3,\"way\":0},{\"src\":\"lfo2\",\"dest\":\"color\",\"depth\":0.3,\"via\":\"macro1\"}]");
        check (plain.second == 0 && quiet.second == 3, "links are kept with the project");
        std::printf ("  without links %.1f dB, turned down by a link %.1f dB\n", plain.first, quiet.first); check (quiet.first < plain.first - 6.0, "a link moves what it points at");
        plugin->setStateInformation (was.getData(), (int) was.getSize());
    }

    // section outputs, switched on through the saved state like the settings page does
    std::printf ("section outputs:\n");
    juce::MemoryBlock state;
    plugin->getStateInformation (state);
    auto xml = pluginState (state);
    check (xml != nullptr, "state is readable xml");
    std::printf ("  saved by version %s\n", xml->getStringAttribute ("version").toRawUTF8());
    {
        auto extra = juce::JSON::parse (xml->getStringAttribute ("extra"));
        if (! extra.isObject()) extra = juce::var (new juce::DynamicObject());
        juce::var settings (new juce::DynamicObject());
        settings.getDynamicObject()->setProperty ("outs", 1);
        extra.getDynamicObject()->setProperty ("settings", settings);
        xml->setAttribute ("extra", juce::JSON::toString (extra, true));
        const auto withOuts = withPluginState (state, *xml);
        plugin->setStateInformation (withOuts.getData(), (int) withOuts.getSize());
    }
    if (auto* p = findParam ("violins i technique")) p->setValueNotifyingHost (p->getValueForText ("normale"));
    bad = play (5.0, chord, rms);
    printRms();
    check (bad == 0, "no bad samples");
    bool all = true; for (int c = 1; c < 10; ++c) all = all && db (rms[c]) > -75.0;
    check (all, "each section plays on its own output");
    check (db (rms[0]) > -60.0, "main still carries the hall");

    // reading ahead: the host is told how much later everything sounds
    std::printf ("reading ahead:\n");
    {
        const auto withAhead = [&] (int mode)
        {
            juce::MemoryBlock s; plugin->getStateInformation (s);
            auto x = pluginState (s);
            auto extra = juce::JSON::parse (x->getStringAttribute ("extra"));
            juce::var settings (new juce::DynamicObject());
            settings.getDynamicObject()->setProperty ("outs", 1);
            settings.getDynamicObject()->setProperty ("ahead", mode);
            extra.getDynamicObject()->setProperty ("settings", settings);
            x->setAttribute ("extra", juce::JSON::toString (extra, true));
            const auto m = withPluginState (s, *x);
            plugin->setStateInformation (m.getData(), (int) m.getSize());
        };
        withAhead (3);
        std::printf ("  latency %d\n", plugin->getLatencySamples());
        check (std::abs (plugin->getLatencySamples() - 48000) <= 512, "a second of latency when it reads a second ahead");
        bad = play (3.0, chord, rms);
        check (bad == 0 && db (rms[0]) > -50.0, "plays while reading ahead");
        withAhead (1);
        check (plugin->getLatencySamples() == 0, "no latency when it only remembers");
    }

    // exports: the same part renders the same every time, whatever was played live before
    std::printf ("export:\n");
    {
        auto render = [&] (std::vector<float>& out)
        {
            plugin->setNonRealtime (true);
            plugin->prepareToPlay (48000.0, 512);
            out.clear();
            for (int b = 0; b < 200; ++b)
            {
                juce::MidiBuffer midi; chord (b, midi);
                buf.clear(); plugin->processBlock (buf, midi);
                for (int i = 0; i < 512; ++i) out.push_back (buf.getSample (0, i));
            }
            plugin->setNonRealtime (false);
            plugin->prepareToPlay (48000.0, 512);
        };
        std::vector<float> a, b;
        render (a);
        play (1.5, [] (int k, juce::MidiBuffer& m) { if (k == 1) for (int note : { 50, 62, 69 }) m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 90), 0); }, rms);
        render (b);
        double diff = 0.0; for (size_t i = 0; i < a.size(); ++i) diff = std::max (diff, (double) std::abs (a[i] - b[i]));
        std::printf ("  largest difference between two exports: %g\n", diff);
        check (diff == 0.0, "exports are repeatable");
    }

    // state round trip
    std::printf ("state:\n");
    plugin->getStateInformation (state);
    std::printf ("  %d bytes\n", (int) state.getSize());
    if (auto* p = findParam ("size")) p->setValueNotifyingHost (0.1f);
    plugin->setStateInformation (state.getData(), (int) state.getSize());
    const float restored = findParam ("size")->getValue();
    check (std::abs (restored - 0.9f) < 0.01f, "size restored");

    // a session from 1.0: none of the new parameters stored. They must take their defaults.
    std::printf ("session from 1.0:\n");
    {
        auto old = pluginState (state);
        const juce::StringArray added { "shorts", "scoop", "fswing", "faccent" };
        for (auto* c = old->getFirstChildElement(); c != nullptr;)
        {
            auto* next = c->getNextElement();
            const auto id = c->getStringAttribute ("id");
            if (added.contains (id) || id.startsWith ("fig_") || id.startsWith ("fdiv_") || id.startsWith ("flen_") || id.startsWith ("fshift_")) old->removeChildElement (c, true);
            c = next;
        }
        old->setAttribute ("version", "1.0.0");
        if (auto* p = findParam ("violins i figure")) p->setValueNotifyingHost (p->getValueForText ("gallop"));
        if (auto* p = findParam ("shorts")) p->setValueNotifyingHost (0.0f);
        const auto oldState = withPluginState (state, *old);
        plugin->setStateInformation (oldState.getData(), (int) oldState.getSize());
        const auto fig = findParam ("violins i figure")->getCurrentValueAsText();
        const auto shorts = findParam ("shorts")->getCurrentValueAsText();
        std::printf ("  violins i figure %s, shorts %s, size %.2f\n", fig.toRawUTF8(), shorts.toRawUTF8(), findParam ("size")->getValue());
        check (fig == "off", "new parameters take their defaults");
        check (std::abs (findParam ("size")->getValue() - 0.9f) < 0.01f, "old values load");
        bad = play (2.0, chord, rms);
        check (bad == 0 && db (rms[0]) > -50.0, "plays after loading");
    }
    // arranger off, strings only: like a string ensemble patch, the brass outputs stay silent
    std::printf ("arranger off:\n");
    {
        auto* arr = findParam ("arranger"); auto* orch = findParam ("orchestra");
        check (arr != nullptr && orch != nullptr, "arranger and orchestra parameters exist");
        if (arr != nullptr && orch != nullptr)
        {
            arr->setValueNotifyingHost (1.0f); orch->setValueNotifyingHost (1.0f / 6.0f);
            std::printf ("  arranger %s, orchestra %s\n", arr->getCurrentValueAsText().toRawUTF8(), orch->getCurrentValueAsText().toRawUTF8());
            // let what was playing before fade out first
            play (3.0, [] (int k, juce::MidiBuffer& m) { if (k == 0) m.addEvent (juce::MidiMessage::allNotesOff (1), 0); }, rms);
            bad = play (3.0, chord, rms);
            printRms();
            double strings = 0.0, brass = 0.0;
            for (int c = 1; c <= 5; ++c) strings += rms[c];
            for (int c = 7; c <= 9; ++c) brass += rms[c];
            check (bad == 0 && db (strings) > -50.0, "strings play");
            check (brass == 0.0 && rms[6] == 0.0, "woodwinds and brass stay silent");
            arr->setValueNotifyingHost (0.0f); orch->setValueNotifyingHost (0.0f);
        }
    }

    // the other orchestras: every section still plays, a plucked one rings out while the key is held
    std::printf ("instruments:\n");
    {
        auto* world = findParam ("instruments"); auto* v1 = findParam ("violins i instrument"); auto* morph = findParam ("instrument morph"); auto* size = findParam ("size");
        check (world != nullptr && v1 != nullptr && morph != nullptr && size != nullptr, "instrument parameters exist");
        if (world != nullptr && v1 != nullptr && morph != nullptr && size != nullptr)
        {
            const float size0 = size->getValue();
            auto quiet = [&] { play (3.0, [] (int k, juce::MidiBuffer& m) { if (k == 0) m.addEvent (juce::MidiMessage::allNotesOff (1), 0); }, rms); };
            size->setValueNotifyingHost (1.0f);
            constexpr int kWorlds = 10;   // besides the symphony orchestra
            for (int w = 1; w <= kWorlds; ++w)
            {
                world->setValueNotifyingHost ((float) w / (float) kWorlds);
                quiet(); bad = play (3.0, chord, rms); printRms();
                int playing = 0; for (int c = 1; c < 10; ++c) playing += db (rms[c]) > -60.0 ? 1 : 0;
                check (bad == 0 && playing == 9, juce::String (world->getCurrentValueAsText() + " orchestra plays in every section").toRawUTF8());
            }
            for (int i = 0; i <= 83; ++i) if (v1->getText ((float) i / 83.0f, 64).equalsIgnoreCase ("pipa")) v1->setValueNotifyingHost ((float) i / 83.0f);
            std::printf ("  violins i are now %s\n", v1->getCurrentValueAsText().toRawUTF8());
            quiet(); play (1.0, chord, rms); const double struck = rms[1];
            play (5.0, [] (int, juce::MidiBuffer&) {}, rms); play (1.0, [] (int, juce::MidiBuffer&) {}, rms);
            std::printf ("  pipa %.0f dB when struck, %.0f dB after six seconds\n", db (struck), db (rms[1]));
            check (db (struck) > -45.0 && db (rms[1]) < db (struck) - 25.0, "a plucked string rings out");
            v1->setValueNotifyingHost (0.0f); world->setValueNotifyingHost (0.0f); size->setValueNotifyingHost (size0); quiet();
        }
    }

    // tuning: a maqam by name, then a scale from a Scala file through the saved state; both measured in what comes out
    std::printf ("tuning:\n");
    {
        auto set = [&] (const char* id, const char* text) { setText (id, text); };
        for (const char* still : { "vibrato", "drift", "detune", "humanise", "breath", "hall mix", "bleed", "scoop", "playing style" }) if (auto* p = findParam (still)) p->setValueNotifyingHost (0.0f);
        set ("arranger", "off"); set ("zones", "unison"); set ("orchestra", "strings");
        auto pitch = [&] (int note, double cents)
        {   // how strongly the sound repeats at the wanted period, against a little to either side
            std::vector<float> x;
            for (int b = 0; b < 150; ++b)
            {
                juce::MidiBuffer m; if (b == 4) m.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 0);
                buf.clear(); plugin->processBlock (buf, m);
                if (b > 80) for (int i = 0; i < 512; ++i) x.push_back (buf.getSample (2, i) + buf.getSample (3, i));   // the first violins, on their own output
            }
            juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, note), 0); buf.clear(); plugin->processBlock (buf, off);
            for (int b = 0; b < 200; ++b) { juce::MidiBuffer none; buf.clear(); plugin->processBlock (buf, none); }
            const double want = 440.0 * std::pow (2.0, ((note - 69) + cents / 100.0) / 12.0);
            double best = -1.0e9, at = 0.0;
            for (double c = -60.0; c <= 60.0; c += 1.0)
            {   // power at the first partials of the candidate
                const double f = want * std::pow (2.0, c / 1200.0); double sum = 0.0;
                for (int h = 1; h <= 3; ++h)
                {
                    double re = 0.0, im = 0.0; const double w = 2.0 * juce::MathConstants<double>::pi * f * h / 48000.0;
                    for (size_t i = 0; i < x.size(); ++i) { const double win = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * (double) i / (double) x.size()); re += win * x[i] * std::cos (w * (double) i); im += win * x[i] * std::sin (w * (double) i); }
                    sum += std::sqrt (re * re + im * im);
                }
                if (sum > best) { best = sum; at = c; }
            }
            std::printf ("  key %d: %+.0f cents from the wanted pitch\n", note, at);
            return std::fabs (at) < 4.0;
        };
        set ("tuning scale", "maqam rast"); set ("tuning root", "c");
        check (pitch (64, -45.0), "e is half flat in rast");
        check (pitch (67, 2.0), "g stays a fifth");
        juce::MemoryBlock st; plugin->getStateInformation (st);
        auto x2 = pluginState (st);
        auto extra = juce::JSON::parse (x2->getStringAttribute ("extra")); if (! extra.isObject()) extra = juce::var (new juce::DynamicObject());
        juce::var scale (new juce::DynamicObject()); juce::Array<juce::var> cents; for (int i = 1; i <= 24; ++i) cents.add (50.0 * i);
        scale.getDynamicObject()->setProperty ("name", "quarter tones"); scale.getDynamicObject()->setProperty ("cents", cents);
        extra.getDynamicObject()->setProperty ("scala", scale); x2->setAttribute ("extra", juce::JSON::toString (extra, true));
        const auto withScale = withPluginState (st, *x2); plugin->setStateInformation (withScale.getData(), (int) withScale.getSize());
        set ("tuning scale", "scala file");
        check (pitch (61, -50.0), "a scala file with 24 notes: the key above c is a quarter tone up");
        plugin->setStateInformation (state.getData(), (int) state.getSize());
    }

    // drones: the pipes in the horns' seat hold their low d under a tune, and only when they should
    std::printf ("drones:\n");
    {
        auto drone = [&] (const char* mode)
        {   // strength of the tenor drone, d below middle c, on the horns' own output
            setText ("drones", mode); double re = 0.0, im = 0.0; int n = 0;
            for (int b = 0; b < 300; ++b)
            {
                juce::MidiBuffer m; if (b == 4) m.addEvent (juce::MidiMessage::noteOn (1, 74, (juce::uint8) 100), 0);
                buf.clear(); plugin->processBlock (buf, m);
                if (b > 150) for (int i = 0; i < 512; ++i, ++n) { const double w = 2.0 * juce::MathConstants<double>::pi * 146.83 / 48000.0 * n; const double x = buf.getSample (14, i) + buf.getSample (15, i); re += x * std::cos (w); im += x * std::sin (w); }
            }
            juce::MidiBuffer off; off.addEvent (juce::MidiMessage::noteOff (1, 74), 0); buf.clear(); plugin->processBlock (buf, off);
            for (int b = 0; b < 300; ++b) { juce::MidiBuffer none; buf.clear(); plugin->processBlock (buf, none); }
            return db (std::sqrt (re * re + im * im) / n);
        };
        for (const char* still : { "drift", "detune", "hall mix", "bleed" }) if (auto* p = findParam (still)) p->setValueNotifyingHost (0.0f);
        setText ("instruments", "irish"); setText ("tuning scale", "irish pipes"); setText ("tuning root", "d");
        const double with = drone ("key note"), without = drone ("off");
        std::printf ("  tenor drone %.0f dB, without %.0f dB\n", with, without);
        check (with > -60.0 && with > without + 20.0, "the pipes hold their drone under the tune");
        plugin->setStateInformation (state.getData(), (int) state.getSize());
    }

    // a session from 1.6: instruments are kept by their place in the list, which has grown since
    std::printf ("session from 1.6:\n");
    {
        auto old = pluginState (state);
        for (auto* c : old->getChildIterator())
        {
            const auto id = c->getStringAttribute ("id");
            if (id == "world") c->setAttribute ("value", 2.0);
            if (id == "in_v1") c->setAttribute ("value", 6.0);
            if (id == "im_lb") c->setAttribute ("value", 20.0);
        }
        old->setAttribute ("version", "1.6.0");
        const auto oldState = withPluginState (state, *old);
        plugin->setStateInformation (oldState.getData(), (int) oldState.getSize());
        auto text = [&] (const char* n) { auto* p = findParam (n); return p != nullptr ? p->getCurrentValueAsText() : juce::String ("missing"); };
        std::printf ("  %s, violins i %s, low brass morphs to %s\n", text ("instruments").toRawUTF8(), text ("violins i instrument").toRawUTF8(), text ("low brass morphs to").toRawUTF8());
        check (text ("instruments") == "mongolian" && text ("violins i instrument") == "pipa" && text ("low brass morphs to") == "long song", "older sessions keep their instruments");
        check (text ("tuning scale") == "equal", "and stay in equal tuning");
        for (auto* c : old->getChildIterator()) if (c->getStringAttribute ("id") == "tscale") c->setAttribute ("value", 34.0);
        old->setAttribute ("version", "1.7.0");
        const auto scalaState = withPluginState (state, *old);
        plugin->setStateInformation (scalaState.getData(), (int) scalaState.getSize());
        check (text ("tuning scale") == "scala file", "a session from 1.7 keeps its scala file, though scales were added");
        plugin->setStateInformation (state.getData(), (int) state.getSize());
    }

    // a session from 1.1: one brass section. Horns, trumpets and low brass all take its settings.
    std::printf ("session from 1.1:\n");
    {
        auto old = pluginState (state);
        for (auto* c = old->getFirstChildElement(); c != nullptr;)
        {
            auto* next = c->getNextElement();
            const auto id = c->getStringAttribute ("id");
            if (id.endsWith ("_tp") || id.endsWith ("_lb") || id == "harm" || id == "morph" || id == "trills" || id.startsWith ("cm_")) old->removeChildElement (c, true);
            if (id == "t_br") c->setAttribute ("value", 4.0);   // cuivre
            c = next;
        }
        old->setAttribute ("version", "1.1.0");
        const auto oldState = withPluginState (state, *old);
        plugin->setStateInformation (oldState.getData(), (int) oldState.getSize());
        const auto hn = findParam ("horns technique")->getCurrentValueAsText();
        const auto tp = findParam ("trumpets technique")->getCurrentValueAsText();
        const auto lb = findParam ("low brass technique")->getCurrentValueAsText();
        std::printf ("  horns %s, trumpets %s, low brass %s\n", hn.toRawUTF8(), tp.toRawUTF8(), lb.toRawUTF8());
        check (hn == tp && tp == lb && hn != "normale", "brass settings carry over to all three sections");
        auto* trp = findParam ("trills");
        const auto tr = trp != nullptr ? trp->getCurrentValueAsText() : juce::String ("(missing)");
        std::printf ("  trills %s\n", tr.toRawUTF8());
        check (tr.equalsIgnoreCase ("fixed"), "trills in older projects keep their fixed step");
        bad = play (2.0, chord, rms);
        check (bad == 0 && db (rms[0]) > -50.0, "plays after loading");
    }
    plugin->releaseResources();
    std::printf (failures == 0 ? "PASS\n" : "FAIL (%d)\n", failures);
    return failures == 0 ? 0 : 1;
}
