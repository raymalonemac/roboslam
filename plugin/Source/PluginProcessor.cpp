// RoboSlam plugin processor. Copyright (c) 2026 Ray Malone. MIT licence.
#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

using namespace roboslam;

namespace
{
juce::String paramId (int kind, int id)
{
    return juce::String (kind == 0 ? "v_" : "s_") + (kind == 0 ? kVocoderInfo[id].id : kSynthInfo[id].id);
}

std::unique_ptr<juce::RangedAudioParameter> makeParam (int kind, int id)
{
    const ParamInfo& p = kind == 0 ? kVocoderInfo[id] : kSynthInfo[id];
    juce::String name = kind == 0 ? juce::String (p.name) : "Synth " + juce::String (p.name);
    // The web interface maps knob travel f to value as lo + (hi - lo) * f^skew;
    // JUCE's skew is the inverse exponent.
    juce::NormalisableRange<float> range (p.lo, p.hi, p.steps > 0 ? 1.0f : 0.0f, 1.0f / p.skew);
    juce::String unit = p.unit;
    auto attrs = juce::AudioParameterFloatAttributes()
        .withLabel (unit == "%" ? juce::String() : unit)
        .withStringFromValueFunction ([unit] (float v, int) {
            if (unit == "%") return juce::String (juce::roundToInt (v * 100.0f)) + "%";
            if (unit == "Hz") return v >= 1000.0f ? juce::String (v / 1000.0f, 2) + " k" : juce::String (v, v < 10.0f ? 2 : 0);
            if (unit == "ms") return juce::String (v, v < 10.0f ? 1 : 0);
            return juce::String (v, 1);
        });
    return std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { paramId (kind, id), 1 }, name, range, p.def, attrs);
}
}  // namespace

RoboSlamProcessor::RoboSlamProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Voice", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Carrier (sidechain)", juce::AudioChannelSet::stereo(), false)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "ROBOSLAM", createLayout())
{
    for (int i = 0; i < kParamCount; ++i) vp[(size_t) i] = apvts.getRawParameterValue (paramId (0, i));
    for (int i = 0; i < kSynthParamCount; ++i) sp[(size_t) i] = apvts.getRawParameterValue (paramId (1, i));
    carrier = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter ("carrier"));
    vocoder.Init (48000.0f);
    synth.Init (48000.0f);
}

juce::AudioProcessorValueTreeState::ParameterLayout RoboSlamProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    for (int i = 0; i < kParamCount; ++i) l.add (makeParam (0, i));
    for (int i = 0; i < kSynthParamCount; ++i) l.add (makeParam (1, i));
    l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "carrier", 1 }, "Carrier",
        juce::StringArray { "Synth", "Sidechain", "Synth + sidechain" }, 0));
    return l;
}

juce::RangedAudioParameter* RoboSlamProcessor::param (int kind, int id) const
{
    return apvts.getParameter (paramId (kind, id));
}

float RoboSlamProcessor::value (int kind, int id) const
{
    return kind == 0 ? vp[(size_t) id]->load() : sp[(size_t) id]->load();
}

void RoboSlamProcessor::setFromEditor (int kind, int id, float plainValue)
{
    if (kind == 2) { if (carrier) { carrier->beginChangeGesture(); *carrier = juce::jlimit (0, 2, (int) plainValue); carrier->endChangeGesture(); } return; }
    if (id < 0 || id >= (kind == 0 ? (int) kParamCount : (int) kSynthParamCount)) return;
    if (auto* p = param (kind, id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
        p->endChangeGesture();
    }
}

void RoboSlamProcessor::setCurrentProgram (int index)
{
    if (index < 0 || index >= kPresetCount) return;
    currentPreset.store (index);
    float v[kParamCount], s[kSynthParamCount];
    PresetValues (index, v, s);
    for (int i = 0; i < kParamCount; ++i) setFromEditor (0, i, v[i]);
    for (int i = 0; i < kSynthParamCount; ++i) setFromEditor (1, i, s[i]);
}

const juce::String RoboSlamProcessor::getProgramName (int index)
{
    return index >= 0 && index < kPresetCount ? juce::String (kPresets[index].name) : juce::String();
}

bool RoboSlamProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    const auto in = layouts.getMainInputChannelSet();
    if (! (in.isDisabled() || in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo())) return false;
    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! (sc.isDisabled() || sc == juce::AudioChannelSet::mono() || sc == juce::AudioChannelSet::stereo())) return false;
    }
    return true;
}

void RoboSlamProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    vocoder.Init ((float) sampleRate);
    synth.Init ((float) sampleRate);
    keyboard.reset (sampleRate);
    scratch = juce::jlimit (64, 4096, samplesPerBlock);
    for (auto* v : { &voice, &extL, &extR, &carL, &carR, &outL, &outR }) v->assign ((size_t) scratch, 0.0f);
    inCopy.setSize (2, juce::jmax (1, samplesPerBlock));
    sideCopy.setSize (2, juce::jmax (1, samplesPerBlock));
    pedal = false;
}

void RoboSlamProcessor::handleMidi (const juce::MidiMessage& m)
{
    if (m.isNoteOn()) synth.NoteOn (m.getNoteNumber(), m.getFloatVelocity());
    else if (m.isNoteOff()) synth.NoteOff (m.getNoteNumber());
    else if (m.isPitchWheel()) synth.SetPitchBend ((float) (m.getPitchWheelValue() - 8192) / 8192.0f * 2.0f);
    else if (m.isAllNotesOff() || m.isAllSoundOff()) synth.AllNotesOff();
    else if (m.isSustainPedalOn()) { pedal = true; synth.Set (kHold, 1.0f); }
    else if (m.isSustainPedalOff()) { pedal = false; synth.Set (kHold, sp[kHold]->load()); }
}

void RoboSlamProcessor::render (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>* side,
                                juce::AudioBuffer<float>& out, int start, int count)
{
    const int mode = carrier ? carrier->getIndex() : 0;
    while (count > 0)
    {
        const int n = juce::jmin (count, scratch);
        const int inCh = in.getNumChannels();
        for (int i = 0; i < n; ++i)
        {
            float s = 0.0f;
            for (int c = 0; c < inCh; ++c) s += in.getSample (c, start + i);
            voice[(size_t) i] = inCh > 0 ? s / (float) inCh : 0.0f;
        }
        const bool haveSide = side != nullptr && side->getNumChannels() > 0;
        for (int i = 0; i < n; ++i)
        {
            extL[(size_t) i] = haveSide ? side->getSample (0, start + i) : 0.0f;
            extR[(size_t) i] = haveSide ? side->getSample (juce::jmin (1, side->getNumChannels() - 1), start + i) : 0.0f;
        }
        if (mode == 1)
        {
            std::copy_n (extL.data(), n, carL.data());
            std::copy_n (extR.data(), n, carR.data());
        }
        else
        {
            synth.Process (carL.data(), carR.data(), (size_t) n);
            if (mode == 2)
                for (int i = 0; i < n; ++i) { carL[(size_t) i] += extL[(size_t) i]; carR[(size_t) i] += extR[(size_t) i]; }
        }
        vocoder.Process (voice.data(), carL.data(), carR.data(), outL.data(), outR.data(), (size_t) n);
        if (out.getNumChannels() >= 2)
        {
            out.copyFrom (0, start, outL.data(), n);
            out.copyFrom (1, start, outR.data(), n);
        }
        else if (out.getNumChannels() == 1)
        {
            for (int i = 0; i < n; ++i) out.setSample (0, start + i, 0.5f * (outL[(size_t) i] + outR[(size_t) i]));
        }
        start += n;
        count -= n;
    }
}

void RoboSlamProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    keyboard.removeNextBlockOfMessages (midi, n);

    for (int i = 0; i < kParamCount; ++i) vocoder.Set (i, vp[(size_t) i]->load());
    for (int i = 0; i < kSynthParamCount; ++i) synth.Set (i, sp[(size_t) i]->load());
    if (pedal) synth.Set (kHold, 1.0f);

    // Copy the inputs: the output bus shares channels with them.
    auto mainIn = getBusBuffer (buffer, true, 0);
    auto& in = inCopy;
    in.setSize (juce::jmax (1, mainIn.getNumChannels()), n, false, false, true);
    in.clear();
    for (int c = 0; c < mainIn.getNumChannels(); ++c) in.copyFrom (c, 0, mainIn, c, 0, n);
    auto& side = sideCopy;
    const bool hasSide = getBusCount (true) > 1 && getBus (true, 1) != nullptr && getBus (true, 1)->isEnabled();
    if (hasSide)
    {
        auto sc = getBusBuffer (buffer, true, 1);
        side.setSize (juce::jmax (1, sc.getNumChannels()), n, false, false, true);
        side.clear();
        for (int c = 0; c < sc.getNumChannels(); ++c) side.copyFrom (c, 0, sc, c, 0, n);
    }
    auto out = getBusBuffer (buffer, false, 0);

    int pos = 0;
    for (const auto meta : midi)
    {
        const int at = juce::jlimit (0, n, meta.samplePosition);
        if (at > pos) { render (in, hasSide ? &side : nullptr, out, pos, at - pos); pos = at; }
        handleMidi (meta.getMessage());
    }
    if (pos < n) render (in, hasSide ? &side : nullptr, out, pos, n - pos);
    for (int c = out.getNumChannels(); c < buffer.getNumChannels(); ++c) buffer.clear (c, 0, n);

    // Display data for the editor.
    const auto& m = vocoder.meters();
    display.bands.store (m.bands);
    for (int k = 0; k < kMaxBands; ++k)
    {
        display.voice[(size_t) k].store (m.voice[k]);
        display.output[(size_t) k].store (m.output[k]);
    }
    display.unvoiced.store (m.unvoiced);
    display.voiceIn.store (m.voice_in);
    display.gainReduction.store (m.gain_reduction);
    float pk = 0.0f;
    for (int c = 0; c < out.getNumChannels(); ++c) pk = juce::jmax (pk, out.getMagnitude (c, 0, n));
    display.peak.store (juce::jmax (pk, display.peak.load()));
    int notes[kSynthVoices];
    const int g = synth.GatedNotes (notes, kSynthVoices);
    uint64_t lo = 0, hi = 0;
    for (int i = 0; i < g; ++i) (notes[i] < 64 ? lo : hi) |= (uint64_t) 1 << (notes[i] & 63);
    display.notesLo.store (lo);
    display.notesHi.store (hi);
}

void RoboSlamProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty ("preset", currentPreset.load(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void RoboSlamProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            currentPreset.store ((int) tree.getProperty ("preset", 0));
            apvts.replaceState (tree);
        }
}

juce::AudioProcessorEditor* RoboSlamProcessor::createEditor() { return new RoboSlamEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new RoboSlamProcessor(); }
