// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// MidiShip Link Host — editor: only the MidiShip-M device. Everything is on right-click
// on the device (DeviceView): instrument, fader/encoder bindings, presets, labels, settings.
#pragma once

#include "PluginProcessor.h"
#include "DeviceView.h"

class LinkHostEditor : public juce::AudioProcessorEditor
{
public:
    explicit LinkHostEditor (LinkHostProcessor&);
    ~LinkHostEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int kDeviceW = 306, kDeviceH = 551;

private:
    LinkHostProcessor& proc;
    DeviceView device;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LinkHostEditor)
};
