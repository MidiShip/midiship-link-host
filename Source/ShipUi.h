// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// ShipUi — the MidiShip-M front panel logic of firmware v1 (CC mode): encoder gestures, Edit CC,
// service menu and the 128x64 OLED (same font, positions and screens as src/ms_oled.h).
// Message thread only. The editor draws `pixels` and feeds mouse gestures in.
#pragma once

#include <juce_core/juce_core.h>
#include <atomic>
#include <cstdint>
#include <functional>

class LinkHostProcessor;

class ShipUi
{
public:
    enum class Mode { normal, edit, service };
    enum class View { faders, encoder };
    enum class Service { menu, info, confirmCur, confirmAll, offset };

    explicit ShipUi (LinkHostProcessor& p) : proc (p) {}

    // Encoder (EncButton semantics): turn, turn while pressed, n clicks, hold
    void turn (bool right, bool pressed, bool fast);
    void clicks (int n);
    void hold();

    // Faders
    void editFader (int fader, int v7);          // Edit CC: fader position picks the CC (0..95)
    void setTouch (int fader, bool on);          // mouse/hardware touch: CC number inverted
    int  editPos7[4] { 0, 0, 0, 0 };             // cap position while in Edit

    void showSplash();
    bool splashShown = false;
    void presetsChangedExternally()              { dirty = true; }
    void tick();                                 // 100 Hz

    Mode mode = Mode::normal;
    View view = View::faders;
    Service service = Service::menu;
    int  serviceIndex = 0, scrollOffset = 0;
    bool busy() const                            { return overlayUntil != 0; }

    // OLED framebuffer, 1 = lit. version changes on every redraw.
    uint8_t pixels[64][128] {};
    std::atomic<uint32_t> version { 0 };

private:
    LinkHostProcessor& proc;

    // --- GyverOLED emulation ---
    int curX = 0, curRow = 0, scale = 1;
    bool inv = false;
    void clear();
    void clearRect (int x0, int y0, int x1, int y1);
    void setCursor (int x, int row)              { curX = x; curRow = row; }
    void print (const juce::String&);
    void printNum (int x, int row, int value, int sc = 1, bool invert = false);   // oledPrintNum

    // --- screens ---
    void redraw();
    void drawPreset();
    void drawServiceMenu();
    void drawInfo();
    void drawConfirm (bool all);
    void drawTextScreen (std::function<void()> draw, int ms, std::function<void()> then);
    void drawSynthLine();
    void drawLabel (int slot, bool invert);      // synth parameter name under a fader/the encoder
    juce::String synthLine() const;              // line under the preset: synth / loading / Learn
    int  blinkSlot() const;                      // control waiting for Learn (blinks), else -1

    // --- actions ---
    void presetChange (bool btnPress, bool dir);
    void enterEdit();
    void leaveEdit (bool save);
    void enterService();
    void serviceExecute();
    int  serviceCount() const;
    juce::String serviceItem (int index) const;

    bool dirty = true;
    juce::String shownSynthLine, shownLabel[5];
    bool shownNames = true, blinkOn = false;
    int  shownBlink = -1;
    bool touched[4] {};
    int  shownV7[5] { -1, -1, -1, -1, -1 };
    uint32_t seenMoveSeq[5] {};
    bool shownHwTouch[4] {};
    juce::uint32 encGestureUntil = 0, lastInfoMs = 0;
    juce::uint32 overlayUntil = 0;
    std::function<void()> overlayThen;
    std::function<void()> overlayDraw;

    struct Snapshot { int faderCC[4]; int encCC; int channel; };
    Snapshot editBackup[10];
    int      editBackupPreset = 0;
};
