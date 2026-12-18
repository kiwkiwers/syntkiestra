// Loads the built VST3 like a DAW would: instantiate, play MIDI, check the audio, save and
// restore state. Run: syntkiestra_host_test <path to syntkiestra.vst3>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    if (argc < 2) { std::printf ("usage: host_test <plugin.vst3>\n"); return 2; }
    juce::VST3PluginFormat fmt;
    juce::OwnedArray<juce::PluginDescription> found;
    fmt.findAllTypesForFile (found, argv[1]);
    if (found.isEmpty()) { std::printf ("FAIL: no plugin found\n"); return 1; }
    std::printf ("found: %s by %s, instrument=%d, inputs=%d outputs=%d\n", found[0]->name.toRawUTF8(), found[0]->manufacturerName.toRawUTF8(),
                 (int) found[0]->isInstrument, found[0]->numInputChannels, found[0]->numOutputChannels);
    juce::String err;
    auto plugin = fmt.createInstanceFromDescription (*found[0], 48000.0, 512, err);
    if (plugin == nullptr) { std::printf ("FAIL: %s\n", err.toRawUTF8()); return 1; }
    std::printf ("parameters: %d, latency: %d, tail: %.1f s\n", plugin->getParameters().size(), plugin->getLatencySamples(), plugin->getTailLengthSeconds());
    plugin->setPlayConfigDetails (0, 2, 48000.0, 512);
    plugin->prepareToPlay (48000.0, 512);

    auto findParam = [&] (const juce::String& name) -> juce::AudioProcessorParameter*
    {
        for (auto* p : plugin->getParameters()) if (p->getName (64) == name) return p;
        return nullptr;
    };
    if (auto* p = findParam ("size")) { p->setValueNotifyingHost (0.9f); std::printf ("size -> %s\n", p->getCurrentValueAsText().toRawUTF8()); }
    if (auto* p = findParam ("violins i technique")) { p->setValueNotifyingHost (3.0f / 5.0f); std::printf ("violins i technique -> %s\n", p->getCurrentValueAsText().toRawUTF8()); }
    if (auto* p = findParam ("violins i bow position")) { p->setValueNotifyingHost (0.85f); std::printf ("bow -> %s\n", p->getCurrentValueAsText().toRawUTF8()); }

    juce::AudioBuffer<float> buf (2, 512);
    double sumSq = 0.0; float peak = 0.0f; int bad = 0; long n = 0;
    const int blocks = (int) (48000.0 * 6.0 / 512);
    for (int b = 0; b < blocks; ++b)
    {
        juce::MidiBuffer midi;
        if (b == 5) for (int note : { 48, 55, 64, 67 }) midi.addEvent (juce::MidiMessage::noteOn (1, note, (juce::uint8) 100), 17);
        if (b == 40) midi.addEvent (juce::MidiMessage::controllerEvent (1, 1, 110), 0);
        if (b == 250) for (int note : { 48, 55, 64, 67 }) midi.addEvent (juce::MidiMessage::noteOff (1, note), 3);
        buf.clear();
        plugin->processBlock (buf, midi);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 512; ++i)
            {
                const float x = buf.getSample (c, i);
                if (! std::isfinite (x)) ++bad;
                peak = std::max (peak, std::abs (x)); sumSq += x * x; ++n;
            }
    }
    std::printf ("audio: peak %.1f dBFS, rms %.1f dBFS, bad samples %d\n", 20 * std::log10 (peak + 1e-12), 10 * std::log10 (sumSq / n + 1e-20), bad);

    juce::MemoryBlock state;
    plugin->getStateInformation (state);
    std::printf ("state: %d bytes\n", (int) state.getSize());
    if (auto* p = findParam ("size")) p->setValueNotifyingHost (0.1f);
    plugin->setStateInformation (state.getData(), (int) state.getSize());
    float restored = -1.0f;
    if (auto* p = findParam ("size")) restored = p->getValue();
    std::printf ("restored size: %.2f (expected 0.90)\n", restored);
    plugin->releaseResources();
    const bool ok = bad == 0 && peak > 0.01f && peak <= 1.0f && std::abs (restored - 0.9f) < 0.01f;
    std::printf (ok ? "PASS\n" : "FAIL\n");
    return ok ? 0 : 1;
}
