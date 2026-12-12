// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PluginEditor.h"

LinkHostEditor::LinkHostEditor (LinkHostProcessor& p)
    : AudioProcessorEditor (p), proc (p), device (p)
{
    getLookAndFeel().setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff232326));
    addAndMakeVisible (device);
    setSize (kDeviceW, kDeviceH);
    proc.editorOpened();
}

LinkHostEditor::~LinkHostEditor()
{
    proc.cancelParamLearn();
    proc.editorClosed();
}

void LinkHostEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff141416));
}

void LinkHostEditor::resized()
{
    device.setBounds (getLocalBounds());
}
