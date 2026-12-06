// RoboSlam plugin editor: the web interface in a native WebView.
// Copyright (c) 2026 Ray Malone. MIT licence.
#pragma once

#include <juce_gui_extra/juce_gui_extra.h>
#include "PluginProcessor.h"

class RoboSlamEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit RoboSlamEditor (RoboSlamProcessor&);
    ~RoboSlamEditor() override = default;
    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;
    void onMessage (const juce::var& message);
    std::optional<juce::WebBrowserComponent::Resource> resource (const juce::String& url);

    RoboSlamProcessor& proc;
    juce::WebBrowserComponent web;
    std::vector<float> lastSent;
    int lastPreset = -1;
    bool ready = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RoboSlamEditor)
};
