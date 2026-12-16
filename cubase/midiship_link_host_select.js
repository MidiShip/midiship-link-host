// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// MidiShip Link Host Select — MIDI Remote script for Cubase.
// Talks to the MidiShip Link Host plug-in through the MidiShip-M's own "Host" port (newer firmware: the device
// relays the messages), or over a virtual MIDI port (IAC bus / loopMIDI), by default named
// "MidiShip Host Select" (any name works: the plug-in finds the port by the beacon below):
//   beacon:               F0 7D 4D 53 48 01 F7   (3 times after activation, then only as the answer to
//                         the plug-in's query F0 7D 4D 53 49 01 F7 — no constant traffic)
//   selected track:       F0 7D 4D 53 50 <name, 7-bit ASCII> 00 <r hi> <r lo> <g hi> <g lo> <b hi> <b lo> F7
//                         (colour as 4-bit nibbles; tells apart tracks with the same name)
//      -> the plug-in on that track drives MidiShip-M
//   Quick Control value:  F0 7D 4D 53 51 <k 0..4> <hi> <lo> F7   (14 bit)
//      -> the selected track's Quick Controls 1-4 = faders 1-4, 5 = encoder:
//         when the instrument parameter changes in Cubase (mouse, synth automation),
//         the plug-in window and the motor follow it.
//   Fader value:          pitch bend on MIDI channel k+1 (14 bit), from Link Host in "DAW instrument" mode
//      -> sets Quick Control k of the selected track (the instrument in Cubase follows MidiShip-M).
'use strict'
var midiremote_api = require('midiremote_api_v1')

var driver = midiremote_api.makeDeviceDriver('midiship', 'link_host_select', 'MidiShip Link Host')
var midiInput = driver.mPorts.makeMidiInput('MidiShip Host Select')
var midiOutput = driver.mPorts.makeMidiOutput('MidiShip Host Select')

// Auto-detected on the device's own Host port (MidiShip-M firmware with the Host port: nothing to install;
// macOS / Windows MIDI Services "MidiShip-M Host", classic Windows driver "MIDIIN2 (MidiShip-M)"), or on a
// virtual port called "MidiShip Host Select"; any other name: choose it when adding the surface
driver.makeDetectionUnit().detectPortPair(midiInput, midiOutput)
    .expectInputNameContains('MidiShip-M Host')
    .expectOutputNameContains('MidiShip-M Host')
driver.makeDetectionUnit().detectPortPair(midiInput, midiOutput)
    .expectInputNameContains('MIDIIN2 (MidiShip-M')
    .expectOutputNameContains('MIDIOUT2 (MidiShip-M')
driver.makeDetectionUnit().detectPortPair(midiInput, midiOutput)
    .expectInputNameContains('MidiShip Host Select')
    .expectOutputNameContains('MidiShip Host Select')

var SLOTS = 5
var controls = []
for (var k = 0; k < SLOTS; ++k) {
    if (k < 4) {
        controls[k] = driver.mSurface.makeFader(k * 2, 0, 2, 6)
        controls[k].setTypeVertical()
    } else {
        controls[k] = driver.mSurface.makeKnob(8, 1, 2, 2)
    }
}
driver.mSurface.makeLabelField(0, 6, 10, 1)

// The hand on MidiShip-M fader k (Link Host sends Note On 104+k, channel 1): Cubase treats the control as touched,
// so automation Touch / Latch write while the fader is held and stop when it is released (API 1.1+)
for (var k = 0; k < 4; ++k) {
    if (controls[k].mSurfaceValue.mTouchState) {
        var touch = driver.mSurface.makeCustomValueVariable('touch' + (k + 1))
        touch.mMidiBinding.setInputPort(midiInput).bindToNote(0, 104 + k)
        controls[k].mSurfaceValue.mTouchState.bindTo(touch)
    }
}

var page = driver.mMapping.makePage('Selected track')
var selectedTrack = page.mHostAccess.mTrackSelection.mMixerChannel

var lastTitle = null
var lastColour = -1        // 0xRRGGBB of the selected track, -1 = unknown
var sendSelAt = 0          // selection changed: send name + colour together on the next idle
var assigned = []          // Quick Control k has a parameter on this track
var value = []             // last host value 0..1
var resendAt = 0           // after a selection: send all values again once the plug-in has switched
for (var k = 0; k < SLOTS; ++k) { assigned[k] = false; value[k] = -1 }

function sendTitle(activeDevice, title) {
    var msg = [0xF0, 0x7D, 0x4D, 0x53, 0x50]
    var s = String(title || '')
    for (var i = 0; i < s.length && i < 120; ++i) {
        var c = s.charCodeAt(i)
        msg.push(c >= 32 && c < 127 ? c : 0x3F)   // non-ASCII -> '?' (the plug-in sees the same)
    }
    if (lastColour >= 0) {
        msg.push(0x00)
        for (var sh = 20; sh >= 0; sh -= 4) msg.push((lastColour >> sh) & 0x0F)
    }
    msg.push(0xF7)
    midiOutput.sendMidi(activeDevice, msg)
}

function sendValue(activeDevice, k) {
    if (!assigned[k] || value[k] < 0) return
    var v = Math.max(0, Math.min(16383, Math.round(value[k] * 16383)))
    midiOutput.sendMidi(activeDevice, [0xF0, 0x7D, 0x4D, 0x53, 0x51, k, (v >> 7) & 0x7F, v & 0x7F, 0xF7])
}

function bindSlot(k) {
    var qc = selectedTrack.mQuickControls.getByIndex(k)
    // Link Host in "DAW instrument" mode sends fader k as pitch bend on MIDI channel k+1 (14 bit)
    controls[k].mSurfaceValue.mMidiBinding.setInputPort(midiInput).bindToPitchBend(k)
    page.makeValueBinding(controls[k].mSurfaceValue, qc)
    controls[k].mSurfaceValue.mOnTitleChange = function (activeDevice, objectTitle, valueTitle) {
        assigned[k] = String(valueTitle || '') !== ''
        console.log('MidiShip QC' + (k + 1) + ': ' + objectTitle + ' / ' + valueTitle)
    }
    controls[k].mSurfaceValue.mOnProcessValueChange = function (activeDevice, v) {
        value[k] = v
        sendValue(activeDevice, k)
    }
}
for (var k = 0; k < SLOTS; ++k) bindSlot(k)

// Selecting a track fires the title and/or colour callback (only what changed), so both just mark
// the selection; name + colour go out together on the next idle tick, and once more 250 ms later
// in case the plug-in on that track was still busy.
function selectionChanged() {
    sendSelAt = Date.now() + 30
    resendAt = Date.now() + 400
}

selectedTrack.mOnTitleChange = function (activeDevice, activeMapping, title) {
    lastTitle = title
    selectionChanged()
}

selectedTrack.mOnColorChange = function (activeDevice, activeMapping, r, g, b, a, isActive) {
    lastColour = (Math.round(r * 255) << 16) | (Math.round(g * 255) << 8) | Math.round(b * 255)
    selectionChanged()
}

// beacon: Link Host finds the script's port by it, whatever the virtual port is called
var beaconLeft = 3, beaconAt = 0
midiInput.mOnSysex = function (activeDevice, data) {
    // the plug-in asks "where are you?" (it opened the port or Rescan): answer once
    var o = data[0] === 0xF0 ? 1 : 0
    if (data.length >= o + 4 && data[o] === 0x7D && data[o + 1] === 0x4D && data[o + 2] === 0x53 && data[o + 3] === 0x49) {
        beaconLeft = Math.max(beaconLeft, 1)
        beaconAt = 0
    }
}
page.mOnIdle = function (activeDevice) {
    if (beaconLeft > 0 && Date.now() >= beaconAt) {
        --beaconLeft
        beaconAt = Date.now() + 1500
        midiOutput.sendMidi(activeDevice, [0xF0, 0x7D, 0x4D, 0x53, 0x48, 0x01, 0xF7])
    }
    if (sendSelAt !== 0 && Date.now() >= sendSelAt && lastTitle !== null) {
        sendSelAt = 0
        sendTitle(activeDevice, lastTitle)
    }
    if (resendAt !== 0 && Date.now() >= resendAt) {
        resendAt = 0
        if (lastTitle !== null) sendTitle(activeDevice, lastTitle)
        for (var k = 0; k < SLOTS; ++k) sendValue(activeDevice, k)
    }
}

page.mOnActivate = function (activeDevice) {
    beaconLeft = 3
    beaconAt = 0
    if (lastTitle !== null) sendTitle(activeDevice, lastTitle)
}
