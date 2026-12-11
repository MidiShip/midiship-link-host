// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// MidiShip Link Host — вид устройства (копия редактора link-plugin как Component): original GUI in the style of the MidiShip-M controller
// (matte black box, four 100 mm faders with aluminium caps, OLED, knurled encoder knob).
#pragma once

#include "PluginProcessor.h"

class DeviceView : public juce::Component,
                           private juce::Timer
{
public:
    explicit DeviceView (LinkHostProcessor&);
    ~DeviceView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    void timerCallback() override;

    // geometry (mm -> px)
    float k() const;
    juce::Point<float> boxOrigin() const;
    juce::Point<float> mm (float x, float y) const;         // box-relative mm -> px
    juce::Rectangle<float> mmRect (float x, float y, float w, float h) const;
    int  faderAt (juce::Point<float>) const;
    bool onKnob (juce::Point<float>) const;
    bool onOled (juce::Point<float>) const;
    float faderNorm (int i) const;                          // shown cap position 0..1
    float capCentreY (float norm) const;                    // px

    void drawBox (juce::Graphics&);
    void drawFader (juce::Graphics&, int i);
    void drawOled (juce::Graphics&);
    void drawKnob (juce::Graphics&);
    void showMenu (int forSlot);
    void showParamPicker (int slot);
    juce::PopupMenu instrumentMenu();
    juce::PopupMenu settingsMenu();
    juce::Rectangle<int> slotScreenBounds (int slot) const;
    void oledClick (juce::Point<float>);
    void knobTurn (bool right, bool pressed);

    LinkHostProcessor& proc;
    juce::Image noise;

    // mouse state
    int   dragFader = -1;
    float dragOffsetPx = 0.0f, dragStartNorm = 0.0f, dragStartY = 0.0f;
    bool  knobDown = false, knobDragged = false, knobHoldFired = false;
    juce::uint32 knobDownMs = 0, lastClickMs = 0, lastTurnMs = 0;
    int   clickCount = 0;
    float knobAccum = 0.0f, wheelAccum = 0.0f, lastDragY = 0.0f, lastDragX = 0.0f;
    float knobAngle = -0.6f, shownKnobAngle = -0.6f;
    bool  shownDriving = true;
    int   shownEnc7 = -1;
    juce::uint32 wheelGestureUntil[kNumFaders] {};

    // repaint tracking
    uint32_t shownOledVersion = 0;
    float    shownNorm[kNumFaders] {};
    bool     shownTouch[kNumFaders] {};


    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DeviceView)
};
