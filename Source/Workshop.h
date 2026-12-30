// Your own instruments, as they are saved with a project and on disk, and the thread that listens to recordings.
#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "engine/Own.h"
#include "engine/Learn.h"

namespace workshop
{
// {"slots": [null or {"name", "src", "body", "hab", "size", "bright", "noise", "vib", "start"} x 8], "taught": [...]}
// src, body and hab are instrument numbers, or "t0" for the first of the taught ones.
sk::own::Recipes toRecipes (const juce::var& own);
juce::var toVar (const sk::own::Taught& t);
bool fromVar (const juce::var& v, sk::own::Taught& t);

// instruments on disk, one .skinstrument file each, in Documents/syntkiestra/instruments
constexpr const char* kExt = ".skinstrument";
juce::File folder();
juce::var list();
bool save (const juce::String& name, const juce::var& instrument);
bool remove (const juce::String& name);
void reveal (const juce::String& name);

class Teacher : private juce::Thread
{
public:
    Teacher() : juce::Thread ("syntkiestra teacher") {}
    ~Teacher() override { cancel(); }
    using Done = std::function<void (juce::var)>;
    void clear() { cancel(); clips.clear(); }
    bool add (double sampleRate, const juce::String& base64, int level = -1);   // 16-bit samples; 0 soft, 1 medium, 2 loud, -1 not said
    void run (int as, Done done);                               // answers on the message thread
    void cancel() { stop.store (true); stopThread (8000); }
    float progress() const { return amount.load(); }
    std::shared_ptr<const std::vector<float>> note (int index) const { const juce::ScopedLock sl (heardLock); return index >= 0 && index < (int) heard.size() ? heard[(size_t) index] : nullptr; }   // one of the notes it listened to last, 48 kHz
private:
    void run() override;
    std::vector<sk::learn::Clip> clips; int kind = 0; Done finished; std::vector<std::shared_ptr<const std::vector<float>>> heard; juce::CriticalSection heardLock;
    std::atomic<float> amount { 0.0f }; std::atomic<bool> stop { false };
};
} // namespace workshop
