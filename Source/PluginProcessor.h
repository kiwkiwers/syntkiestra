#pragma once
#include <array>
#include <atomic>
#include <juce_audio_processors/juce_audio_processors.h>
#include "engine/Engine.h"

class SyntkiestraProcessor : public juce::AudioProcessor
{
public:
    SyntkiestraProcessor();
    ~SyntkiestraProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "syntkiestra"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 10.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- shared with the editor (message thread unless noted)
    juce::UndoManager undoManager;
    float windowScale = 1.0f;   // how large the window was last time
    juce::AudioProcessorValueTreeState apvts;
    sk::Engine engine;

    // state that is not a host parameter: stage layout, settings, modulation routes,
    // MIDI learn map and the interface's own state. Stored as JSON text.
    void setExtra (const juce::String& key, const juce::var& value);
    juce::var getExtra (const juce::String& key) const;
    juce::var getAllExtra() const;
    std::atomic<int> stateVersion { 0 };   // bumped when the host restores a state

    // MIDI learn (audio thread reads, message thread writes)
    std::atomic<int> learnParam { -1 };
    std::atomic<int> learnedCc { -1 }, learnedParam { -1 };
    std::array<std::atomic<int>, 128> ccMap;
    void clearMidiMap();

    // a recorded note, played once beside everything else (listening to what an instrument was made from). nullptr: stop
    void playSound (std::shared_ptr<const std::vector<float>> sound48k);
    // the workshop's instruments as they would be with a change that isn't kept yet; back to the saved ones with an empty one
    void tryOwn (const juce::var& own);

    // file-backed store shared by every instance (favourites, interface preferences)
    static juce::File storeFile();
    static juce::var readStore();
    static void writeStore (const juce::var& store);

    // user presets: one .skpreset file (JSON) each, in Documents/syntkiestra/presets
    static constexpr const char* kPresetExt = ".skpreset";
    static juce::File presetFolder();
    static juce::File presetFile (const juce::String& name);
    static juce::var listPresets();                       // array of preset objects, each with "name"
    static bool savePreset (const juce::String& name, const juce::var& preset);
    static bool deletePreset (const juce::String& name);  // moves the file to the recycle bin
    static juce::var readPresetFile (const juce::File& f); // null if it isn't a preset

    // the take: what every section played since playback started, as a MIDI file in Documents/syntkiestra/midi
    juce::var takeInfo() const;
    juce::File writeTake (int section) const;   // -1: all sections, one track each

private:
    std::vector<std::atomic<float>*> raw;
    std::vector<juce::RangedAudioParameter*> params;
    std::vector<sk::MidiEvent> events;
    std::array<int, 128> ccLast {};   // where the wheel that moves the open fader was
    juce::SpinLock soundLock; std::shared_ptr<const std::vector<float>> sound; double soundAt = 0.0; float soundG = 1.0f; bool soundEnds = false;
    void addSound (float* l, float* r, int n);
    juce::AudioBuffer<float> monoScratch;
    juce::var extra;   // DynamicObject
    mutable juce::CriticalSection extraLock;

    void pushExtraToEngine();
    void updateLatency();
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SyntkiestraProcessor)
};
