// RoboSlam plugin processor. Copyright (c) 2026 Ray Malone. MIT licence.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include <array>
#include <atomic>
#include <vector>

#include "params.h"
#include "presets.h"
#include "roboslam.h"
#include "synth.h"

class RoboSlamProcessor : public juce::AudioProcessor
{
public:
    RoboSlamProcessor();
    ~RoboSlamProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "RoboSlam"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 1.0; }

    int getNumPrograms() override { return roboslam::kPresetCount; }
    int getCurrentProgram() override { return currentPreset.load(); }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // Parameter access by engine index (kind 0 = vocoder, 1 = synth).
    juce::RangedAudioParameter* param (int kind, int id) const;
    float value (int kind, int id) const;
    void setFromEditor (int kind, int id, float plainValue);
    juce::AudioParameterChoice* carrierParam() const { return carrier; }

    // Notes from the on-screen keyboard.
    juce::MidiMessageCollector keyboard;

    // Audio thread -> editor (read on the message thread).
    struct Display
    {
        std::array<std::atomic<float>, roboslam::kMaxBands> voice {}, output {};
        std::atomic<int> bands { 20 };
        std::atomic<float> unvoiced { 0 }, voiceIn { 0 }, gainReduction { 0 }, peak { 0 };
        std::atomic<uint64_t> notesLo { 0 }, notesHi { 0 };
    } display;

    std::atomic<int> currentPreset { 0 };
    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void render (const juce::AudioBuffer<float>& in, const juce::AudioBuffer<float>* side,
                 juce::AudioBuffer<float>& out, int start, int count);
    void handleMidi (const juce::MidiMessage&);

    roboslam::Vocoder vocoder;
    roboslam::Synth synth;
    std::array<std::atomic<float>*, roboslam::kParamCount> vp {};
    std::array<std::atomic<float>*, roboslam::kSynthParamCount> sp {};
    juce::AudioParameterChoice* carrier = nullptr;
    std::vector<float> voice, extL, extR, carL, carR, outL, outR;
    int scratch = 0;
    juce::AudioBuffer<float> inCopy, sideCopy;
    bool pedal = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RoboSlamProcessor)
};
