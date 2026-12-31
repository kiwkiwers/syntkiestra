#include "PluginEditor.h"
#include "BinaryData.h"

namespace
{
std::vector<std::byte> bytes (const char* data, int size)
{
    std::vector<std::byte> v ((size_t) size);
    std::memcpy (v.data(), data, (size_t) size);
    return v;
}

// Serve the page as plain ASCII: some web views ignore the declared charset, so every non-ASCII
// character becomes an escape (\uXXXX inside scripts, &#x...; elsewhere). The page source stays UTF-8.
juce::String asciiPage (const char* data, int size)
{
    const auto src = juce::String::fromUTF8 (data, size);
    juce::String out;
    out.preallocateBytes ((size_t) size + 4096);
    bool inScript = false;
    for (auto p = src.getCharPointer(); ! p.isEmpty();)
    {
        if (*p == '<')
        {
            if (! inScript && juce::CharacterFunctions::compareIgnoreCaseUpTo (p, juce::CharPointer_ASCII ("<script"), 7) == 0) inScript = true;
            else if (inScript && juce::CharacterFunctions::compareIgnoreCaseUpTo (p, juce::CharPointer_ASCII ("</script"), 8) == 0) inScript = false;
        }
        const auto c = (uint32_t) p.getAndAdvance();
        if (c < 128) { out << (juce::juce_wchar) c; continue; }
        if (! inScript) { out << "&#x" << juce::String::toHexString ((int) c) << ";"; continue; }
        auto esc = [&out] (uint32_t u) { out << "\\u" << juce::String::toHexString ((int) u).paddedLeft ('0', 4); };
        if (c > 0xFFFF) { const auto v = c - 0x10000; esc (0xD800 + (v >> 10)); esc (0xDC00 + (v & 0x3FF)); }
        else esc (c);
    }
    return out;
}

juce::var array (const float* x, int n)
{
    juce::Array<juce::var> a;
    for (int i = 0; i < n; ++i) a.add (std::round (x[i] * 1000.0f) / 1000.0f);
    return a;
}
} // namespace

SyntkiestraEditor::SyntkiestraEditor (SyntkiestraProcessor& p)
    : AudioProcessorEditor (p), proc (p), browser (makeOptions())
{
    // attach every host parameter to its relay
    const auto& defs = sk::paramDefs();
    size_t si = 0, ci = 0;
    for (const auto& d : defs)
    {
        auto* param = proc.apvts.getParameter (d.id);
        if (d.isChoice) comboAttachments.push_back (std::make_unique<juce::WebComboBoxParameterAttachment> (*param, *comboRelays[ci++], &proc.undoManager));
        else sliderAttachments.push_back (std::make_unique<juce::WebSliderParameterAttachment> (*param, *sliderRelays[si++], &proc.undoManager));
    }
    addAndMakeVisible (browser);
    browser.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());

    setResizable (true, true);
    panel = (bool) proc.getExtra ("ui")["mods"];
    shape (juce::roundToInt ((float) kH * proc.windowScale));
    seenStateVersion = proc.stateVersion.load();
    startTimerHz (30);
}

SyntkiestraEditor::~SyntkiestraEditor()
{   // nobody is listening to a single instrument any more
    stopTimer(); proc.engine.audition (-1); proc.playSound (nullptr); if (trying) proc.tryOwn ({});
}

juce::WebBrowserComponent::Options SyntkiestraEditor::makeOptions()
{
    auto o = juce::WebBrowserComponent::Options {}
                 .withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
                 .withWinWebView2Options (juce::WebBrowserComponent::Options::WinWebView2 {}
                                              .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("syntkiestra-webview"))
                                              .withBackgroundColour (juce::Colour (0xff3a3f44))
                                              .withStatusBarDisabled()
                                              .withBuiltInErrorPageDisabled())
                 .withNativeIntegrationEnabled()
                 .withKeepPageLoadedWhenBrowserIsHidden()
                 .withResourceProvider ([this] (const auto& url) { return getResource (url); });

    for (const auto& d : sk::paramDefs())
    {
        if (d.isChoice)
        {
            comboRelays.push_back (std::make_unique<juce::WebComboBoxRelay> (d.id));
            o = o.withOptionsFrom (*comboRelays.back());
        }
        else
        {
            sliderRelays.push_back (std::make_unique<juce::WebSliderRelay> (d.id));
            o = o.withOptionsFrom (*sliderRelays.back());
        }
    }

    using Args = const juce::Array<juce::var>&;
    using Done = juce::WebBrowserComponent::NativeFunctionCompletion;

    o = o.withNativeFunction ("panel", [this] (Args a, Done done) { setPanel (a.size() > 0 && (bool) a[0]); done (getWidth()); });
    o = o.withNativeFunction ("getInit", [this] (Args, Done done)
    {
        auto* obj = new juce::DynamicObject();
        obj->setProperty ("extra", proc.getAllExtra());
        obj->setProperty ("store", SyntkiestraProcessor::readStore());
        obj->setProperty ("version", JucePlugin_VersionString);
        obj->setProperty ("host", juce::PluginHostType().getHostDescription());
        obj->setProperty ("presets", SyntkiestraProcessor::listPresets());
        obj->setProperty ("instruments", workshop::list());
        obj->setProperty ("presetFolder", SyntkiestraProcessor::presetFolder().getFullPathName());
        done (juce::var (obj));
    });
    // ---- user presets, one file each
    o = o.withNativeFunction ("presetList", [] (Args, Done done) { done (SyntkiestraProcessor::listPresets()); });
    o = o.withNativeFunction ("presetSave", [] (Args a, Done done)
    {
        done (a.size() >= 2 && SyntkiestraProcessor::savePreset (a[0].toString(), a[1]));
    });
    o = o.withNativeFunction ("presetDelete", [] (Args a, Done done)
    {
        done (a.size() >= 1 && SyntkiestraProcessor::deletePreset (a[0].toString()));
    });
    o = o.withNativeFunction ("presetReveal", [] (Args a, Done done)
    {
        const auto f = a.size() >= 1 ? SyntkiestraProcessor::presetFile (a[0].toString()) : juce::File();
        if (f.existsAsFile()) f.revealToUser(); else SyntkiestraProcessor::presetFolder().startAsProcess();
        done (true);
    });
    o = o.withNativeFunction ("presetImport", [this] (Args, Done done)
    {
        // copies the chosen files into the preset folder and answers with their names
        chooser = std::make_unique<juce::FileChooser> ("import presets", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory),
                                                       juce::String ("*") + SyntkiestraProcessor::kPresetExt);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                              [done] (const juce::FileChooser& fc)
                              {
                                  juce::Array<juce::var> names;
                                  for (const auto& f : fc.getResults())
                                  {
                                      auto v = SyntkiestraProcessor::readPresetFile (f);
                                      if (! v.isObject()) continue;
                                      const auto name = v["name"].toString();
                                      if (SyntkiestraProcessor::savePreset (name, v)) names.add (name);
                                  }
                                  done (names);
                              });
    });
    o = o.withNativeFunction ("presetExport", [this] (Args a, Done done)
    {
        if (a.size() < 1) { done (false); return; }
        const auto src = SyntkiestraProcessor::presetFile (a[0].toString());
        if (! src.existsAsFile()) { done (false); return; }
        chooser = std::make_unique<juce::FileChooser> ("export preset",
                                                       juce::File::getSpecialLocation (juce::File::userDesktopDirectory).getChildFile (src.getFileName()),
                                                       juce::String ("*") + SyntkiestraProcessor::kPresetExt);
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                              [done, src] (const juce::FileChooser& fc)
                              {
                                  auto dest = fc.getResult();
                                  if (dest == juce::File()) { done (false); return; }
                                  if (! dest.hasFileExtension (SyntkiestraProcessor::kPresetExt)) dest = dest.withFileExtension (SyntkiestraProcessor::kPresetExt);
                                  done (src.copyFileTo (dest));
                              });
    });
    o = o.withNativeFunction ("setExtra", [this] (Args a, Done done)
    {
        if (a.size() >= 2) proc.setExtra (a[0].toString(), a[1]);
        done (true);
    });
    o = o.withNativeFunction ("storeWrite", [] (Args a, Done done)
    {
        if (a.size() >= 1) SyntkiestraProcessor::writeStore (a[0]);
        done (true);
    });
    o = o.withNativeFunction ("uiNote", [this] (Args a, Done done)
    {
        if (a.size() >= 2) proc.engine.uiNote ((int) a[0], (int) a[1]);
        done (true);
    });
    // ---- your own instruments
    o = o.withNativeFunction ("instList", [] (Args, Done done) { done (workshop::list()); });
    o = o.withNativeFunction ("instSave", [] (Args a, Done done) { done (a.size() >= 2 && workshop::save (a[0].toString(), a[1])); });
    o = o.withNativeFunction ("instDelete", [] (Args a, Done done) { done (a.size() >= 1 && workshop::remove (a[0].toString())); });
    o = o.withNativeFunction ("instReveal", [] (Args a, Done done) { workshop::reveal (a.size() >= 1 ? a[0].toString() : juce::String()); done (true); });
    // teaching: the page decodes the recordings and sends them one by one, then asks for the instrument
    o = o.withNativeFunction ("learnClear", [this] (Args, Done done) { teacher.clear(); done (true); });
    o = o.withNativeFunction ("learnClip", [this] (Args a, Done done) { done (a.size() >= 2 && teacher.add ((double) a[0], a[1].toString(), a.size() > 2 ? (int) a[2] : -1)); });
    o = o.withNativeFunction ("learnProgress", [this] (Args, Done done) { done ((double) teacher.progress()); });
    o = o.withNativeFunction ("learnCancel", [this] (Args, Done done) { teacher.cancel(); done (true); });
    o = o.withNativeFunction ("learnPlay", [this] (Args a, Done done) { proc.playSound (a.size() >= 1 && (int) a[0] >= 0 ? teacher.note ((int) a[0]) : nullptr); done (true); });
    // hearing one instrument by itself, and one that isn't kept yet
    o = o.withNativeFunction ("audition", [this] (Args a, Done done)
    {
        proc.engine.audition (a.size() >= 1 ? (int) a[0] : -1, a.size() >= 2 ? (int) a[1] : 0, a.size() >= 3 && (bool) a[2]);
        done (true);
    });
    o = o.withNativeFunction ("ownTry", [this] (Args a, Done done) { trying = a.size() >= 1 && a[0].isObject(); proc.tryOwn (trying ? a[0] : juce::var()); done (true); });
    o = o.withNativeFunction ("learnRun", [this] (Args a, Done done)
    {
        juce::Component::SafePointer<juce::Component> safe (this);
        teacher.run (a.size() >= 1 ? (int) a[0] : 0, [safe, done] (juce::var r) { if (safe != nullptr) done (r); });
    });
    // ---- the take: drag it into the host, or find its file
    o = o.withNativeFunction ("takeInfo", [this] (Args, Done done) { done (proc.takeInfo()); });
    o = o.withNativeFunction ("takeDrag", [this] (Args a, Done done)
    {
        const auto f = proc.writeTake (a.size() >= 1 ? (int) a[0] : -1);
        if (! f.existsAsFile()) { done (false); return; }
        done (true);
        juce::Component::SafePointer<juce::Component> safe (this);
        juce::MessageManager::callAsync ([safe, f]
        {
            if (safe != nullptr) juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, safe.getComponent());
        });
    });
    o = o.withNativeFunction ("takeReveal", [this] (Args a, Done done)
    {
        const auto f = proc.writeTake (a.size() >= 1 ? (int) a[0] : -1);
        if (f.existsAsFile()) f.revealToUser();
        done (f.existsAsFile());
    });
    o = o.withNativeFunction ("panic", [this] (Args, Done done) { proc.engine.panic(); done (true); });
    o = o.withNativeFunction ("midiLearn", [this] (Args a, Done done)
    {
        const int idx = a.size() >= 1 ? sk::paramIndex (a[0].toString().toStdString()) : -1;
        proc.learnParam.store (idx);
        done (idx);
    });
    o = o.withNativeFunction ("openUrl", [] (Args a, Done done)
    {
        if (a.size() >= 1)
        {
            const juce::URL u (a[0].toString());
            if (u.getScheme() == "https") u.launchInDefaultBrowser();
        }
        done (true);
    });
    o = o.withNativeFunction ("storeFolder", [] (Args, Done done)
    {
        SyntkiestraProcessor::storeFile().getParentDirectory().createDirectory();
        SyntkiestraProcessor::storeFile().getParentDirectory().startAsProcess();
        done (true);
    });
    return o;
}

std::optional<juce::WebBrowserComponent::Resource> SyntkiestraEditor::getResource (const juce::String& url)
{
    // JUCE hands over the path ("/", "/juce/juce.js"); strip the root too in case a full URL arrives
    auto path = url;
    const auto& root = juce::WebBrowserComponent::getResourceProviderRoot();
    if (path.startsWith (root)) path = path.substring (root.length());
    path = path.upToFirstOccurrenceOf ("?", false, false).upToFirstOccurrenceOf ("#", false, false).trimCharactersAtStart ("/");
    if (path.isEmpty() || path == "index.html")
    {
        static const juce::String page = asciiPage (BinaryData::index_html, BinaryData::index_htmlSize);
        const auto ascii = page.toRawUTF8();
        return juce::WebBrowserComponent::Resource { bytes (ascii, (int) std::strlen (ascii)), "text/html; charset=utf-8" };
    }
    if (path == "juce/juce.js")
    {
        // JUCE's frontend library, repackaged as a classic script: ES module imports are not
        // allowed from every web view's custom URL scheme, a plain script always loads.
        static const juce::String bridge = []
        {
            auto interop = juce::String::fromUTF8 (BinaryData::check_native_interop_js, BinaryData::check_native_interop_jsSize);
            auto lib = juce::String::fromUTF8 (BinaryData::index_js, BinaryData::index_jsSize)
                           .replace ("import \"./check_native_interop.js\";", "");
            const int e = lib.lastIndexOf ("export {");
            if (e >= 0) lib = lib.substring (0, e) + "window.Juce = {" + lib.substring (e + 8);
            return "(function () {\n" + interop + "\n" + lib + "\n})();\n";
        }();
        const auto utf8 = bridge.toRawUTF8();
        return juce::WebBrowserComponent::Resource { bytes (utf8, (int) std::strlen (utf8)), "text/javascript; charset=utf-8" };
    }
    return std::nullopt;
}

void SyntkiestraEditor::timerCallback()
{
    // the host restored a state: the page reloads its own copy of the extra state
    if (const int v = proc.stateVersion.load(); v != seenStateVersion)
    {
        seenStateVersion = v;
        browser.emitEventIfBrowserIsVisible ("stateRestored", proc.getAllExtra());
    }
    // MIDI learn finished on the audio thread
    if (const int cc = proc.learnedCc.exchange (-1); cc >= 0)
    {
        const int idx = proc.learnedParam.exchange (-1);
        if (idx >= 0)
        {
            auto map = proc.getExtra ("midimap");
            auto* m = map.isObject() ? map.getDynamicObject() : nullptr;
            juce::var fresh (new juce::DynamicObject());
            auto* f = fresh.getDynamicObject();
            const juce::String id (sk::paramDefs()[(size_t) idx].id);
            if (m != nullptr)
                for (const auto& p : m->getProperties())
                    if (p.value.toString() != id) f->setProperty (p.name, p.value);
            f->setProperty (juce::String (cc), id);
            proc.setExtra ("midimap", fresh);
            auto* ev = new juce::DynamicObject();
            ev->setProperty ("cc", cc); ev->setProperty ("param", id); ev->setProperty ("map", fresh);
            browser.emitEventIfBrowserIsVisible ("learned", juce::var (ev));
        }
    }
    // only forward new frames: when the host isn't running audio, the page animates on its own
    if (! proc.engine.readSnapshot (snap) || snap.frame == 0 || snap.frame == lastFrame) return;
    lastFrame = snap.frame;
    auto* o = new juce::DynamicObject();
    o->setProperty ("frame", (int) snap.frame);
    o->setProperty ("sec", array (snap.secLevel, sk::kNumSections));
    juce::Array<juce::var> pitches;
    for (int s = 0; s < sk::kNumSections; ++s) pitches.add (array (snap.secPitch[s], snap.secVoices[s]));
    o->setProperty ("pitch", pitches);
    o->setProperty ("chair", array (snap.chair, 64));
    juce::Array<juce::var> lines;
    for (int c = 0; c < 64; ++c) lines.add ((int) snap.chairLine[c]);
    o->setProperty ("line", lines);
    o->setProperty ("key", juce::Array<juce::var> { (int) snap.keyTonic, (int) snap.keyScale });
    o->setProperty ("peak", array (snap.outPeak, 2));
    o->setProperty ("dyn", snap.dynLive);
    o->setProperty ("mod", array (snap.mod, sk::NUM_SRC));
    juce::Array<juce::var> held;
    for (int i = 0; i < snap.heldCount; ++i) held.add ((int) snap.held[i]);
    o->setProperty ("held", held);
    o->setProperty ("mpe", (bool) snap.mpeActive);
    o->setProperty ("players", (int) snap.playersSounding);
    o->setProperty ("cpu", std::round (snap.cpu * 1000.0f) / 1000.0f);
    juce::Array<juce::var> fig;
    for (int s = 0; s < sk::kNumSections; ++s) fig.add ((int) snap.figStep[s]);
    o->setProperty ("fig", fig);
    o->setProperty ("ks", (int) snap.keyswitch);
    o->setProperty ("routed", (int) snap.routedSections);
    if (snap.openKinds != 0) o->setProperty ("open", juce::Array<juce::var> { std::round (snap.open * 1000.0f) / 1000.0f, (int) snap.openKinds });
    if (snap.foresees > 0) o->setProperty ("ahead", juce::Array<juce::var> { (int) snap.foresees, (int) snap.nextNotes });
    juce::Array<juce::var> ins;
    for (int s = 0; s < sk::kNumSections; ++s) ins.add ((int) snap.instrument[s]);
    o->setProperty ("ins", ins);
    if (snap.overtone > 0 && snap.drone >= 0) o->setProperty ("ot", juce::Array<juce::var> { (int) snap.drone, (int) snap.overtone });
    browser.emitEventIfBrowserIsVisible ("engine", juce::var (o));
}

void SyntkiestraEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff3a3f44)); }
void SyntkiestraEditor::resized()
{
    browser.setBounds (getLocalBounds());
    if (shaped && getHeight() > 0) proc.windowScale = juce::jlimit (0.6f, 2.0f, (float) getHeight() / (float) kH);   // the next window opens as large as this one
}

void SyntkiestraEditor::shape (int height)
{
    const int w = kW + (panel ? kPanel : 0);
    if (const auto* d = juce::Desktop::getInstance().getDisplays().getDisplayForRect (isShowing() ? getScreenBounds() : juce::Rectangle<int> (0, 0, 10, 10)))
    {   // as large as before, or as large as the screen allows
        const auto area = d->userArea; if (area.getWidth() > 400) height = juce::jmin (height, (int) ((double) area.getWidth() * kH / w));
    }
    height = juce::jlimit (kH * 6 / 10, kH * 2, height);
    setResizeLimits (w * 6 / 10, kH * 6 / 10, w * 2, kH * 2);
    if (auto* c = getConstrainer()) c->setFixedAspectRatio ((double) w / (double) kH);
    setSize (juce::roundToInt ((double) height * w / kH), height);
    shaped = true;
}

void SyntkiestraEditor::setPanel (bool open)
{
    if (open == panel) return;
    panel = open;
    if (open) { before = getHeight(); shape (before); opened = getHeight(); }   // on a small screen everything gets a little smaller,
    else shape (before > 0 && getHeight() == opened ? before : getHeight());     // and as large as it was when the panel closes
}
