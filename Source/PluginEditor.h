#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"
#include "Workshop.h"

// The interface is a web page (ui/index.html) shown in the system web view (WebView2 on
// Windows). Every host parameter is bound through a JUCE relay, so automation, undo and
// MIDI learn all go through the same path as a mouse drag.
class SyntkiestraEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    static constexpr int kW = 1280, kH = 720;

    explicit SyntkiestraEditor (SyntkiestraProcessor&);
    ~SyntkiestraEditor() override;

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;
    juce::WebBrowserComponent::Options makeOptions();
    std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url);

    SyntkiestraProcessor& proc;
    std::vector<std::unique_ptr<juce::WebSliderRelay>> sliderRelays;
    std::vector<std::unique_ptr<juce::WebComboBoxRelay>> comboRelays;
    juce::WebBrowserComponent browser;
    std::vector<std::unique_ptr<juce::WebSliderParameterAttachment>> sliderAttachments;
    std::vector<std::unique_ptr<juce::WebComboBoxParameterAttachment>> comboAttachments;
    std::unique_ptr<juce::FileChooser> chooser;
    workshop::Teacher teacher;   // listens to recordings on its own thread; stops when the window closes
    int seenStateVersion = 0;
    bool trying = false;   // the engine plays an instrument of the workshop that isn't kept yet
    uint32_t lastFrame = 0;
    sk::Snapshot snap;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SyntkiestraEditor)
};
