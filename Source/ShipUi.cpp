// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ShipUi.h"
#include "PluginProcessor.h"
#include "OledFont.h"

namespace
{
    constexpr int oledXPos[4] = { 3, 37, 71, 105 };     // ms_config.h
    constexpr int kEncCcMax   = 95;                     // ENC_CC_COUNT
    constexpr int kEncFast    = 5;                      // ENC_FAST
    constexpr int kEncGestureMs = 400;

    juce::uint32 nowMs() { return juce::Time::getMillisecondCounter(); }
    juce::String onOff (bool b) { return b ? "On " : "Off"; }

    constexpr int kLabelX[4] = { 0, 33, 66, 98 };      // name labels: 5 characters per fader column
    constexpr int kBlinkMs = 280;

    // Only what the OLED font has (ASCII); drop the rest
    juce::String oledAscii (const juce::String& s)
    {
        juce::String out;
        for (auto c : s)
            if (c >= 32 && c < 127) out << juce::String::charToString (c);
        return out.trim();
    }

    // Word longer than the space: first drop lower-case vowels (except the first letter), then cut
    juce::String squeeze (juce::String w, int width)
    {
        if (w.length() <= width) return w;
        juce::String t = w.substring (0, 1);
        for (int i = 1; i < w.length(); ++i)
            if (! juce::String ("aeiouy").containsChar (w[i])) t << juce::String::charToString (w[i]);
        return t.substring (0, width);
    }

    // Parameter name over several lines of width characters: whole words, long ones squeezed
    juce::StringArray wrapName (const juce::String& name, int width, int lines)
    {
        juce::StringArray words;
        words.addTokens (oledAscii (name), " _-:/()[],.", "");
        words.removeEmptyStrings();
        juce::StringArray out;
        juce::String cur;
        const bool fitsPlain = oledAscii (name).trim().length() <= width * lines;
        for (auto w : words)
        {
            if (! fitsPlain || w.length() > width) w = squeeze (w, width);
            if (cur.isEmpty()) cur = w;
            else if (cur.length() + 1 + w.length() <= width) cur << " " << w;
            else { out.add (cur); cur = w; }
        }
        if (cur.isNotEmpty()) out.add (cur);
        while (out.size() > lines) out.remove (out.size() - 1);
        return out;
    }
}

//==============================================================================
// GyverOLED (OLED_NO_BUFFER): every glyph column overwrites 8*scale pixels, 6 columns per char
// (5 font columns + 1 blank), scale 2 doubles each column bit in X and Y. No line wrap: past x=127 is cut.
void ShipUi::clear()
{
    std::memset (pixels, 0, sizeof (pixels));
}

void ShipUi::clearRect (int x0, int y0, int x1, int y1)
{
    for (int y = juce::jmax (0, y0); y <= juce::jmin (63, y1); ++y)
        for (int x = juce::jmax (0, x0); x <= juce::jmin (127, x1); ++x)
            pixels[y][x] = 0;
}

void ShipUi::print (const juce::String& text)
{
    for (auto c : text)
    {
        if (c < 32 || c > 127) continue;
        if (curX > 127) { curX += 6 * scale; continue; }
        for (int col = 0; col < 6; ++col)
        {
            uint8_t bits = col < 5 ? kOledFont[c - 32][col] : 0;
            if (inv) bits = (uint8_t) ~bits;
            for (int sx = 0; sx < scale; ++sx)
            {
                const int x = curX + sx;
                if (x < 0 || x > 127) continue;
                for (int b = 0; b < 8; ++b)
                    for (int sy = 0; sy < scale; ++sy)
                    {
                        const int y = curRow * 8 + b * scale + sy;
                        if (y >= 0 && y < 64) pixels[y][x] = (bits >> b) & 1;
                    }
            }
            curX += scale;
        }
    }
}

void ShipUi::printNum (int x, int row, int value, int sc, bool invert)
{
    scale = sc;
    inv = invert;
    setCursor (x, row);
    print (juce::String (value));
    if (value < 10) print (" ");
    if (sc == 1 && value < 100) print (" ");
    inv = false;
}

//==============================================================================
void ShipUi::drawPreset()   // oledPreset()
{
    const auto& p = proc.presets[proc.currentPreset];
    scale = 2;
    inv = (mode == Mode::edit);
    setCursor (0, 0);
    const bool ext = proc.extended.load();
    print (ext ? "Pr:" : " Preset:");
    print (juce::String (proc.currentPreset + 1));
    if (proc.currentPreset < 9) print (" ");
    if (ext)
    {
        setCursor (70, 0);
        print ("Ch:");
        print (juce::String (p.channel + 1));
        if (p.channel < 10) print (" ");
    }
    inv = false;
}

int ShipUi::serviceCount() const { return 10; }

juce::String ShipUi::serviceItem (int i) const
{
    switch (i)
    {
        case 0: return "Info";
        case 1: return "Reset cur";
        case 2: return "Reset all";
        case 3: return "14-bit CC " + onOff (proc.cc14.load());
        case 4: return "Send All CC " + onOff (proc.sendAllCC.load());
        case 5: return "Thru CC " + onOff (proc.thruToInstrument.load());
        case 6: return "Host time " + onOff (proc.useHostTime.load());
        case 7: return "Offset " + juce::String (juce::roundToInt (proc.latencyMs.load())) + "ms";
        case 8: return "Rescan port";
        case 9: return "Exit";
        default: return {};
    }
}

void ShipUi::drawServiceMenu()   // oledServiceMenu()
{
    scale = 1;
    setCursor (5, 0);
    print ("Service mode");
    for (int i = 0; i < 6; ++i)   // VISIBLE_MENU_ITEMS
    {
        const int idx = scrollOffset + i;
        if (idx >= serviceCount()) break;
        setCursor (5, i + 1);
        if (idx == serviceIndex) print (service == Service::offset ? "*" : ">");
        else print (" ");
        print (serviceItem (idx));
    }
}

void ShipUi::drawInfo()
{
    scale = 1;
    auto& port = *proc.port;
    setCursor (0, 0); print ("MidiShip Link Host");
    setCursor (0, 1);
    print (proc.deviceSysEx.load() ? "SysEx: ok " + proc.deviceFirmware : juce::String ("SysEx: no answer"));
    setCursor (0, 2);
    if (port.isConnected())
    {
        print (port.getConnectedName().substring (0, 21));
        setCursor (0, 3);
        const int in = port.getInputStatus();
        if (in == 1)      print (proc.cc14.load() ? "MIDI 1.0, 14-bit CC" : "MIDI 1.0, 7-bit CC");
        else if (in == 2) print ("IN busy: off in DAW");
        else              print ("IN: not found");
    }
    else
    {
        print ("Port: not found");
        setCursor (0, 3); print ("Right-click: port");
    }
    setCursor (0, 4); print (juce::String ("Touch notes: ") + (proc.deviceSendsTouch.load() ? "yes" : "no"));
    juce::String hw ("HW CC:");
    for (int i = 0; i < kNumFaders; ++i)
    {
        const int c = proc.devCC[i].load();
        hw << " " << (c < 0 ? juce::String ("-") : juce::String (c));
    }
    const int ch = proc.devCh.load();
    hw << " ch" << (ch < 0 ? juce::String ("-") : juce::String (ch + 1));
    setCursor (0, 5); print (hw);
    static const char* httpText[] = { "-", "ok", "error", "..." };
    setCursor (0, 6);
    if (proc.deviceIp.isEmpty() && proc.port->surfaceHandshake() && proc.port->getHostPortName().isNotEmpty())
    {
        // Cubase: the track the script reports as selected / this plug-in's own track (they must match to switch)
        print ("Sel:" + oledAscii (proc.port->getSelectedStripName()).substring (0, 8) + " Me:" + oledAscii (proc.getTrackNameForUi()).substring (0, 6));
    }
    else if (! proc.port->surfaceHandshake() && proc.port->getHostPortName().isNotEmpty())
    {
        // Cubase port chosen/learned but no script yet: open? messages / SysEx / script SysEx received, last SysEx id
        auto& p = *proc.port;
        const int last = p.hostLastSx.load();
        print (juce::String (p.hostPortOpen() ? "CB:on" : "CB:off") + " m" + juce::String (juce::jmin (999, p.hostRxAll.load()))
               + " s" + juce::String (juce::jmin (99, p.hostRxSysEx.load())) + " k" + juce::String (juce::jmin (99, p.hostRxScript.load()))
               + " " + (last < 0 ? juce::String ("-") : juce::String::toHexString (last)));
    }
    else
    print (proc.deviceIp.isEmpty() ? juce::String ("Wi-Fi: off")
                                   : "Wi-Fi: " + juce::String (httpText[juce::jlimit (0, 3, proc.httpState->load())]));
    if (proc.followSurface.load())
    {
        setCursor (0, 7);
        const auto host = proc.port->getHostPortName();
        if (proc.reaperWithoutTrackInfo() && ! proc.port->surfaceHandshake())   // no Mackie surface set up in REAPER either
            print (juce::String ("REAPER AU: use VST3"));   // AU in REAPER cannot learn which track is selected
        else if (proc.port->surfaceHandshake() && host.isNotEmpty())
            print ("Cubase: " + oledAscii (host).substring (0, 13));   // the script's port
        else
            print (proc.port->surfaceHandshake() ? juce::String ("Surface ok  Click:exit") : juce::String ("Surface --  Click:exit"));
    }
    else
    {
        setCursor (16, 7); print ("Click to exit");
    }
}

void ShipUi::drawConfirm (bool all)   // oledConfirmResetCurrent / oledConfirmResetAll
{
    scale = 2;
    setCursor (34, 0); print ("Reset");
    if (all) { setCursor (46, 3); print ("All"); }
    else     { setCursor (4, 3); print (" Preset:"); print (juce::String (proc.currentPreset + 1)); }
    setCursor (10, 6); print ("<No  Yes>");
}

void ShipUi::drawTextScreen (std::function<void()> draw, int ms, std::function<void()> then)
{
    overlayDraw = std::move (draw);
    overlayThen = std::move (then);
    overlayUntil = nowMs() + (juce::uint32) ms;
    if (overlayUntil == 0) overlayUntil = 1;
    dirty = true;
}

void ShipUi::showSplash()   // oledPresent()
{
    drawTextScreen ([this]
    {
        scale = 2; setCursor (10, 1); print ("MIDI Ship");
        scale = 1; setCursor (13, 5); print ("Link Host");
        setCursor (75 + 6, 5); print ("v1.0");
        setCursor (16, 7); print ("www.midiship.com");
    }, 1500, nullptr);
}

juce::String ShipUi::synthLine() const
{
    auto& sc = *proc.scanner;
    if (proc.learnRow.load() >= 0) return "Learn: move synth knob";
    if (proc.learnSlot.load() >= 0) return "Learn: move MidiShip";
    if (LinkHostProcessor::kMidiFxBuild) return "MIDI FX: CC out";
    if (proc.isLoading())          return "Loading " + oledAscii (proc.instrumentName());
    if (proc.isDawInstrument())    return proc.quickControls.load() ? "Quick Controls" : "Track FX";
    if (proc.hasInstrument())      return oledAscii (proc.instrumentName());
    if (proc.loadError.isNotEmpty()) return "Load failed";
    if (sc.isScanning())           return "Scan VST3 " + juce::String (juce::roundToInt (sc.scanProgress() * 100.0f)) + "%";
    return "No synth";
}

int ShipUi::blinkSlot() const
{
    const int r = proc.learnRow.load();
    return r >= 0 ? r : proc.learnSlot.load();
}

void ShipUi::drawSynthLine()   // line 2: synth name, centred
{
    auto s = shownSynthLine.substring (0, 21);
    scale = 1; inv = false;
    setCursor (juce::jmax (0, (128 - s.length() * 6) / 2), 2);
    print (s);
}

void ShipUi::drawLabel (int slot, bool invert)
{
    scale = 1; inv = invert;
    if (slot == kEncSlot)
    {
        auto lines = wrapName (shownLabel[slot], 21, 2);
        for (int l = 0; l < lines.size(); ++l)
        {
            setCursor ((128 - lines[l].length() * 6) / 2, 6 + l);
            print (lines[l]);
        }
    }
    else
    {
        auto lines = wrapName (shownLabel[slot], 5, 2);
        for (int l = 0; l < lines.size(); ++l)
        {
            const int x = kLabelX[slot] + (5 - lines[l].length()) * 3;   // centred in the column
            setCursor (x, 6 + l);
            print (lines[l]);
        }
    }
    inv = false;
}

void ShipUi::redraw()
{
    clear();
    if (overlayUntil != 0 && overlayDraw) { overlayDraw(); return; }

    if (mode == Mode::service)
    {
        switch (service)
        {
            case Service::menu:
            case Service::offset:     drawServiceMenu(); break;
            case Service::info:       drawInfo(); break;
            case Service::confirmCur: drawConfirm (false); break;
            case Service::confirmAll: drawConfirm (true); break;
        }
        return;
    }

    const auto& p = proc.presets[proc.currentPreset];
    drawPreset();
    if (mode == Mode::edit)   // oledEditMode()
    {
        scale = 2; setCursor (18, 3); print ("Edit CC");
    }
    else drawSynthLine();

    // control label: synth parameter name (if enabled and bound) or CC number; a control waiting for Learn blinks
    const int blink = blinkSlot();
    auto labelHidden = [&] (int slot) { return slot == blink && ! blinkOn; };
    auto useName = [&] (int slot) { return mode == Mode::normal && (shownNames || slot == proc.learnRow.load())
                                           && (shownLabel[slot].isNotEmpty() || slot == proc.learnRow.load()); };

    if (view == View::faders)
    {
        for (int i = 0; i < kNumFaders; ++i)
        {
            if (mode == Mode::normal) printNum (oledXPos[i], 4, proc.value7 (i), 1);   // oledPrintCCVal
            const bool t = mode == Mode::normal && (touched[i] || proc.hwTouched[i].load());
            if (labelHidden (i)) continue;
            if (useName (i) && shownLabel[i].isNotEmpty()) drawLabel (i, t);
            else if (useName (i)) { scale = 1; setCursor (kLabelX[i] + 6, 6); print ("???"); }
            else printNum (oledXPos[i], 6, p.faderCC[i], 2, t);                         // oledFaderParam
        }
    }
    else
    {
        if (mode == Mode::normal) printNum (54, 4, proc.value7 (kEncSlot), 1);   // oledEncoderValue
        if (labelHidden (kEncSlot)) return;
        if (useName (kEncSlot) && shownLabel[kEncSlot].isNotEmpty()) { drawLabel (kEncSlot, false); return; }
        if (useName (kEncSlot)) { scale = 2; setCursor (46, 6); print ("???"); return; }
        scale = 2; setCursor (28, 6); print ("Enc:");                              // oledEncoderDisplay
        printNum (77, 6, p.encCC, 2);                                               // oledEncoderParam
    }
}

//==============================================================================
void ShipUi::presetChange (bool btnPress, bool dir)   // presetChange() of ms_cc.h
{
    auto& cur = proc.currentPreset;
    if (btnPress && dir)       cur = (cur + 1) % kNumPresets;
    else if (btnPress && ! dir) cur = cur == 0 ? kNumPresets - 1 : cur - 1;
    else if (dir && cur < kNumPresets - 1) ++cur;
    else if (! dir && cur > 0) --cur;
    proc.applyPresetFromUser();
    view = View::faders;
    dirty = true;
}

void ShipUi::enterEdit()
{
    for (int i = 0; i < kNumPresets; ++i)
    {
        auto& s = editBackup[i];
        const auto& p = proc.presets[i];
        for (int f = 0; f < kNumFaders; ++f) s.faderCC[f] = p.faderCC[f];
        s.encCC = p.encCC;
        s.channel = p.channel;
    }
    editBackupPreset = proc.currentPreset;
    for (int i = 0; i < kNumFaders; ++i) editPos7[i] = proc.value7 (i);
    mode = Mode::edit;
    view = View::faders;
    dirty = true;
}

void ShipUi::leaveEdit (bool save)
{
    mode = Mode::normal;
    view = View::faders;
    if (save)
    {
        drawTextScreen ([this] { scale = 2; setCursor (20, 0); print ("Presets"); setCursor (30, 3); print ("Saved"); },
                        1000, nullptr);   // oledPresetSaved()
    }
    else
    {
        for (int i = 0; i < kNumPresets; ++i)
        {
            const auto& s = editBackup[i];
            auto& p = proc.presets[i];
            for (int f = 0; f < kNumFaders; ++f) p.faderCC[f] = s.faderCC[f];
            p.encCC = s.encCC;
            p.channel = s.channel;
        }
    }
    proc.applyPresetFromUser (true);
    dirty = true;
}

void ShipUi::enterService()
{
    mode = Mode::service;
    service = Service::menu;
    serviceIndex = 0;
    scrollOffset = 0;
    dirty = true;
}

void ShipUi::serviceExecute()
{
    switch (serviceIndex)
    {
        case 0: service = Service::info; break;
        case 1: service = Service::confirmCur; break;
        case 2: service = Service::confirmAll; break;
        case 3: proc.cc14 = ! proc.cc14.load(); proc.applyPreset (true); break;  // not a preset setting
        case 4: proc.sendAllCC = ! proc.sendAllCC.load(); break;
        case 5: proc.thruToInstrument = ! proc.thruToInstrument.load(); break;
        case 6: proc.useHostTime = ! proc.useHostTime.load(); break;
        case 7: service = Service::offset; break;
        case 8: proc.port->rescanNow(); break;
        case 9: mode = Mode::normal; view = View::faders; break;
        default: break;
    }
    dirty = true;
}

//==============================================================================
void ShipUi::turn (bool right, bool pressed, bool fast)
{
    if (busy()) return;

    if (mode == Mode::service)
    {
        switch (service)
        {
            case Service::menu:   // navigateMenu()
                if (right && serviceIndex < serviceCount() - 1)
                {
                    ++serviceIndex;
                    if (serviceIndex >= scrollOffset + 6) scrollOffset = serviceIndex - 5;
                }
                else if (! right && serviceIndex > 0)
                {
                    --serviceIndex;
                    if (serviceIndex < scrollOffset) scrollOffset = serviceIndex;
                }
                break;
            case Service::offset:
                proc.latencyMs = juce::jlimit (-300.0f, 300.0f,
                                               (float) juce::roundToInt (proc.latencyMs.load()) + (right ? 1.0f : -1.0f) * (fast ? kEncFast : 1));
                break;
            case Service::confirmCur:
            case Service::confirmAll:
            {
                const bool all = service == Service::confirmAll;
                if (! right) { service = Service::menu; break; }   // <No
                if (all) for (auto& p : proc.presets) p.reset();
                else     proc.presets[proc.currentPreset].reset();
                proc.applyPresetFromUser (all);
                drawTextScreen ([this, all]
                {
                    scale = 2;
                    setCursor (34, 0); print ("Reset");
                    if (all) { setCursor (46, 3); print ("All"); }
                    else     { setCursor (4, 3); print (" Preset:"); print (juce::String (proc.currentPreset + 1)); }
                    setCursor (40, 6); print ("DONE");
                }, 2000, [this] { service = Service::menu; });
                break;
            }
            case Service::info: break;
        }
        dirty = true;
        return;
    }

    if (pressed) { presetChange (false, right); return; }   // enc.rightH() / leftH()

    if (mode == Mode::normal)   // adjustEncoderValue()
    {
        view = View::encoder;
        const int nv = proc.value7 (kEncSlot) + (right ? 1 : -1) * (fast ? kEncFast : 1);
        if (nv >= 0 && nv <= 127)
        {
            if (! proc.uiGestureActive (kEncSlot)) proc.uiBeginGesture (kEncSlot);
            proc.uiSetValue (kEncSlot, (float) nv / 127.0f);
            encGestureUntil = nowMs() + kEncGestureMs;
        }
    }
    else   // handleEncoderEdit()
    {
        view = View::encoder;
        auto& cc = proc.presets[proc.currentPreset].encCC;
        if (! right && cc > 0) --cc;
        else if (right && cc < kEncCcMax) ++cc;
        proc.applyPresetFromUser();
    }
    dirty = true;
}

void ShipUi::clicks (int n)
{
    if (busy() || n <= 0) return;

    if (mode == Mode::service)
    {
        if (service == Service::menu)                                   serviceExecute();
        else if (service == Service::info || service == Service::offset) service = Service::menu;
        dirty = true;
        return;
    }

    if (mode == Mode::normal)
    {
        if (n == 5)  { proc.extended = ! proc.extended.load(); dirty = true; return; }
        if (n == 10) { enterService(); return; }
        if (n == 3)  return;   // HUI mode lives in the device only
    }
    else
    {
        if (n == 2) { leaveEdit (false); return; }
        if (n == 3 && proc.extended.load())   // midiChannelChange(true)
        {
            auto& ch = proc.presets[proc.currentPreset].channel;
            ch = (ch + 1) % 16;
            proc.applyPresetFromUser();
            dirty = true;
            return;
        }
    }

    // handlePresetChange()
    if (proc.sendAllCC.load())
    {
        if (n == 1) proc.requestSendAll();
    }
    else
    {
        if (n == 1)      presetChange (true, true);
        else if (n == 4) presetChange (true, false);
    }
}

void ShipUi::hold()
{
    if (busy()) return;
    if (mode == Mode::normal)    enterEdit();
    else if (mode == Mode::edit) leaveEdit (true);
}

void ShipUi::editFader (int f, int v7)   // handleFadersEdit(): EDIT_CC(x) = map(x, 0, 127, 0, 95)
{
    if (mode != Mode::edit || f < 0 || f >= kNumFaders) return;
    editPos7[f] = juce::jlimit (0, 127, v7);
    proc.presets[proc.currentPreset].faderCC[f] = editPos7[f] * 95 / 127;
    view = View::faders;
    proc.applyPresetFromUser();
    dirty = true;
}

void ShipUi::setTouch (int f, bool on)
{
    if (f < 0 || f >= kNumFaders || touched[f] == on) return;
    touched[f] = on;
    dirty = true;
}

void ShipUi::tick()
{
    const auto now = nowMs();

    if (overlayUntil != 0 && now >= overlayUntil)
    {
        overlayUntil = 0;
        overlayDraw = nullptr;
        auto then = std::move (overlayThen);
        overlayThen = nullptr;
        if (then) then();
        dirty = true;
    }

    if (encGestureUntil != 0 && now >= encGestureUntil)
    {
        encGestureUntil = 0;
        proc.uiEndGesture (kEncSlot);
    }

    for (int i = 0; i < kNumSlots; ++i)
    {
        const int v = proc.value7 (i);
        if (v != shownV7[i]) { shownV7[i] = v; dirty = true; }   // the value updates quietly
        // ccEnterFaderView / ccEnterEncoderView: only a hand move (device / GUI) picks the view,
        // not automation, the synth, a timeline jump or a preset; otherwise the screen jumped to the encoder
        const auto ms = proc.userMoveSeq[i].load();
        if (ms == seenMoveSeq[i]) continue;
        seenMoveSeq[i] = ms;
        if (mode != Mode::normal || busy()) continue;
        const auto nv = i == kEncSlot ? View::encoder : View::faders;
        if (view != nv) { view = nv; dirty = true; }
    }

    for (int i = 0; i < kNumFaders; ++i)
    {
        const bool t = proc.hwTouched[i].load();
        if (t != shownHwTouch[i]) { shownHwTouch[i] = t; dirty = true; }
    }

    // synth line, name labels, blinking Learn control
    {
        const auto line = synthLine();
        if (line != shownSynthLine) { shownSynthLine = line; dirty = true; }
        const bool names = proc.showParamNames.load();
        if (names != shownNames) { shownNames = names; dirty = true; }
        for (int i = 0; i < kNumSlots; ++i)
        {
            const auto n = proc.slotParamName (i);
            if (n != shownLabel[i]) { shownLabel[i] = n; dirty = true; }
        }
        const int b = blinkSlot();
        if (b != shownBlink)
        {
            shownBlink = b;
            dirty = true;
            if (b >= 0 && mode == Mode::normal) view = b == kEncSlot ? View::encoder : View::faders;   // show the control that waits
        }
        const bool on = b < 0 || (now / kBlinkMs) % 2 == 0;
        if (on != blinkOn) { blinkOn = on; dirty = true; }
    }

    if (mode == Mode::service && service == Service::info && now - lastInfoMs > 500)
    {
        lastInfoMs = now;
        dirty = true;
    }

    if (dirty)
    {
        dirty = false;
        redraw();
        version.fetch_add (1);
    }
}
