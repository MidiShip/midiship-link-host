# MidiShip Link Host

<img src="screenshot.png" alt="MidiShip Link Host" width="240" align="right">

An **instrument plug-in** for macOS (AU `aumu Mshh Mshp`, VST3 Instrument) that hosts any AU or VST3 synth
and binds its parameters **directly** to the four motorized faders and the encoder of the
**MidiShip-M** controller — no MIDI Learn inside the synth needed.

* Fader → synth parameter, while the host records automation of **Fader 1…4 / Encoder**
  (Touch/Latch work through the controller's touch notes).
* Synth knob, synth automation or synth preset → the motorized fader follows.

Русская версия: [README.ru.md](README.ru.md) · User guide (RU): [docs/USER_GUIDE.pdf](docs/USER_GUIDE.pdf)

## Features
* Load any AU instrument (listed instantly) or VST3 instrument (scanned once, each file in a separate helper
  process — a crashing plug-in is blacklisted instead of taking down the DAW).
* The window is the controller itself; **everything is on right-click**:
  * on a fader / the encoder: *Bind synth parameter…* (searchable list), *Learn* (move a knob in the synth
    window), *Unbind*, *Learn CC*, *CC number*;
  * elsewhere: *Load / Replace instrument* (by manufacturer), *Show synth window*, *Unload*, *Preset 1–10*,
    *Screen labels* (synth parameter name or CC number), *Settings* (MIDI port, 14-bit CC, MIDI 2.0 UMP,
    send offset, release timeout, resend, follow selected track, Wi-Fi address).
* The OLED shows the preset, the loaded synth's name and, under each fader, the bound parameter name or CC number.
  A control waiting for Learn blinks.
* 10 presets, each with its own bindings; encoder click switches presets and the motors jump to the new values.
* Echo protection: one motor target per timeline jump, smooth following of synth knobs, no screen flicker from
  encoder automation.
* Follow selected track: Logic Pro (own virtual Mackie Control surface), Cubase (MIDI Remote script), REAPER.

## Requirements
* macOS 11 or later, Apple silicon or Intel.
* A MidiShip-M controller (USB MIDI). Firmware 1.6 recommended (1.5.5+ works).
* A DAW that hosts AU or VST3 instruments: Logic Pro, Cubase/Nuendo, REAPER, Ableton Live, …

## Installation
Download from the [Releases](../../releases) page:
* **`MidiShip-Link-Host-1.0.0.pkg`** — installs the AU and/or VST3 into `/Library/Audio/Plug-Ins`.
* or the **zip** — copy `MidiShip Link Host.component` to `~/Library/Audio/Plug-Ins/Components` and
  `MidiShip Link Host.vst3` to `~/Library/Audio/Plug-Ins/VST3`.

The release is ad-hoc signed and **not notarized**: open the .pkg with **right-click → Open**
(or System Settings → Privacy & Security → *Open Anyway*), or remove the quarantine flag:

```bash
xattr -dr com.apple.quarantine ~/Downloads/MidiShip-Link-Host-1.0.0.pkg
```

## DAW setup
### Logic Pro
1. Software Instrument track → AU Instruments → MidiShip → **MidiShip Link Host**.
2. Right-click the controller → *Load instrument* → pick a synth; right-click a fader → *Bind synth parameter…*.
3. Automation lanes: **Fader 1…4, Encoder**; use Touch or Latch.
4. Follow selected track: Logic installs a Mackie Control surface on the port
   **MidiShip Link Host Surface** (Control Surfaces → Setup). Keep only one.

### Cubase / Nuendo
1. Instrument track → **MidiShip Link Host** (VST3). Run *Scan VST3 instruments…* once from the load menu.
2. Follow selected track (optional):
   1. Audio MIDI Setup → MIDI window → **IAC Driver** → *Device is online*, add a bus named **MidiShip Host Select**.
   2. Cubase → MIDI Remote Manager → **Import Script** → `MidiShip_LinkHost.midiremote`.
   3. MIDI Remote → *Add MIDI Controller Surface* → MidiShip → **MidiShip Link Host**, ports: IAC *MidiShip Host Select*.

### REAPER
Insert **MidiShip Link Host** (VST3 or AU) on a track; track selection is followed automatically.

## Building from source
Requirements: Xcode, CMake (`brew install cmake`). JUCE 9.0.7 is downloaded automatically by CMake.

```bash
./build.sh            # builds AU + VST3, installs to ~/Library/Audio/Plug-Ins, runs auval
./release.sh          # universal release build, .pkg and .zip in release/
```

Tests: `cmake --build build --target LinkHostTest --config Release` then
`build/LinkHostTest_artefacts/Release/LinkHostTest` (`LINKHOST_JUMP=1` for the motor/echo tests).

## Limitations
* macOS only. The plug-in talks to MidiShip-M directly via CoreMIDI (Logic gives instruments no MIDI output).
* Changing a fader's binding changes the meaning of automation already recorded on that fader.
* Some synths report parameter changes rarely; they are polled every 20 ms.
* Builds are not notarized until a Developer ID certificate is available.

## License
MidiShip Link Host is free software: you can redistribute it and/or modify it under the terms of the
**GNU Affero General Public License v3.0 or later** — see [LICENSE](LICENSE).

It is built with JUCE 9 (used under the AGPLv3), the Steinberg VST3 SDK (MIT), Apple AudioUnitSDK (Apache-2.0)
and other libraries listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md), with licence texts in
[licenses/](licenses/). Synth plug-ins you load into Link Host are not part of this project and keep their own licences.

VST is a registered trademark of Steinberg Media Technologies GmbH. Logic Pro and Audio Units are trademarks of Apple Inc.
Other names are trademarks of their respective owners.
