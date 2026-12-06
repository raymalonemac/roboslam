// RoboSlam plugin editor. Copyright (c) 2026 Ray Malone. MIT licence.
#include "PluginEditor.h"
#include "BinaryData.h"

using namespace roboslam;

namespace
{
juce::WebBrowserComponent::Options webOptions (RoboSlamEditor& owner,
                                               std::function<void (const juce::var&)> onMessage,
                                               juce::WebBrowserComponent::ResourceProvider provider)
{
    juce::ignoreUnused (owner);
    using Opts = juce::WebBrowserComponent::Options;
    return Opts{}
        .withBackend (Opts::Backend::webview2)
        .withWinWebView2Options (Opts::WinWebView2{}
            .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("RoboSlamWebView"))
            .withBackgroundColour (juce::Colour (0xffe4e8ee)))
        .withNativeIntegrationEnabled()
        .withKeepPageLoadedWhenBrowserIsHidden()
        .withEventListener ("rs", std::move (onMessage))
        .withResourceProvider (std::move (provider));
}
}  // namespace

RoboSlamEditor::RoboSlamEditor (RoboSlamProcessor& p)
    : AudioProcessorEditor (p), proc (p),
      web (webOptions (*this,
                       [this] (const juce::var& m) { onMessage (m); },
                       [this] (const juce::String& url) { return resource (url); }))
{
    addAndMakeVisible (web);
    setResizable (true, true);
    setResizeLimits (560, 480, 2600, 2200);
    setSize (1120, 960);
    web.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
    startTimerHz (40);
}

void RoboSlamEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xffe4e8ee)); }
void RoboSlamEditor::resized() { web.setBounds (getLocalBounds()); }

std::optional<juce::WebBrowserComponent::Resource> RoboSlamEditor::resource (const juce::String& url)
{
    const auto path = url.fromFirstOccurrenceOf ("/", false, false).upToFirstOccurrenceOf ("?", false, false);
    if (path.isEmpty() || path == "index.html")
    {
        const auto* bytes = reinterpret_cast<const std::byte*> (BinaryData::index_html);
        return juce::WebBrowserComponent::Resource { std::vector<std::byte> (bytes, bytes + BinaryData::index_htmlSize), "text/html" };
    }
    return std::nullopt;
}

// Messages from the interface: {t:'v'|'s', id, v}, {t:'mode', v}, {t:'on'|'off', n, vel},
// {t:'alloff'}, {t:'preset', i}, {t:'ready'}.
void RoboSlamEditor::onMessage (const juce::var& m)
{
    const auto t = m["t"].toString();
    if (t == "v" || t == "s") proc.setFromEditor (t == "v" ? 0 : 1, (int) m["id"], (float) (double) m["v"]);
    else if (t == "mode") proc.setFromEditor (2, 0, (float) (double) m["v"]);
    else if (t == "on") proc.keyboard.addMessageToQueue (juce::MidiMessage::noteOn (1, (int) m["n"], (float) (double) m["vel"]).withTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001));
    else if (t == "off") proc.keyboard.addMessageToQueue (juce::MidiMessage::noteOff (1, (int) m["n"]).withTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001));
    else if (t == "alloff") proc.keyboard.addMessageToQueue (juce::MidiMessage::allNotesOff (1).withTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001));
    else if (t == "preset") { proc.currentPreset.store ((int) m["i"]); lastPreset = -1; }
    else if (t == "ready") { ready = true; lastSent.clear(); lastPreset = -1; }
}

// Sends meters every tick, and the parameters whenever they change (host
// automation, presets from the host, undo).
void RoboSlamEditor::timerCallback()
{
    if (! ready) return;
    auto* o = new juce::DynamicObject();
    auto& d = proc.display;
    const int bands = d.bands.load();
    juce::Array<juce::var> voice, output, notes;
    for (int k = 0; k < kMaxBands; ++k) { voice.add (d.voice[(size_t) k].load()); output.add (d.output[(size_t) k].load()); }
    const uint64_t lo = d.notesLo.load(), hi = d.notesHi.load();
    for (int n = 0; n < 128; ++n) if (((n < 64 ? lo : hi) >> (n & 63)) & 1) notes.add (n);
    o->setProperty ("voice", voice);
    o->setProperty ("output", output);
    o->setProperty ("bands", bands);
    o->setProperty ("uv", d.unvoiced.load());
    o->setProperty ("vin", d.voiceIn.load());
    o->setProperty ("gr", d.gainReduction.load());
    o->setProperty ("peak", d.peak.exchange (0.0f));
    o->setProperty ("notes", notes);

    std::vector<float> now;
    now.reserve (kParamCount + kSynthParamCount + 1);
    for (int i = 0; i < kParamCount; ++i) now.push_back (proc.value (0, i));
    for (int i = 0; i < kSynthParamCount; ++i) now.push_back (proc.value (1, i));
    now.push_back ((float) (proc.carrierParam() ? proc.carrierParam()->getIndex() : 0));
    const int preset = proc.currentPreset.load();
    if (now != lastSent || preset != lastPreset)
    {
        juce::Array<juce::var> v, s;
        for (int i = 0; i < kParamCount; ++i) v.add (now[(size_t) i]);
        for (int i = 0; i < kSynthParamCount; ++i) s.add (now[(size_t) (kParamCount + i)]);
        o->setProperty ("v", v);
        o->setProperty ("s", s);
        o->setProperty ("car", (int) now.back());
        o->setProperty ("preset", preset);
        lastSent = now;
        lastPreset = preset;
    }
    web.emitEventIfBrowserIsVisible ("state", juce::var (o));
}
