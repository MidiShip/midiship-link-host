# MidiShip Link Host 1.0.0

First release of **MidiShip Link Host** — an AU/VST3 instrument plug-in for macOS that hosts any AU or VST3
synth and binds its parameters directly to the four motorized faders and the encoder of the MidiShip-M controller.

**Highlights**
- Bind synth parameters from a searchable list or by Learn (move a knob in the synth window).
- Two-way: faders move the synth and write host automation (Fader 1–4, Encoder); synth knobs, synth automation
  and presets move the motors.
- Controller-style window; everything on right-click. Synth name and parameter names on the OLED.
- 10 presets with their own bindings, 14-bit CC / MIDI 2.0 UMP, touch notes for Touch/Latch automation.
- Follow selected track: Logic (Mackie surface), Cubase (MIDI Remote script), REAPER.
- Out-of-process VST3 scanning: a crashing plug-in cannot take the DAW down.

**Requirements:** macOS 11+, Apple silicon or Intel; MidiShip-M controller (firmware 1.6 recommended).

**Assets**
- `MidiShip-Link-Host-1.0.0.pkg` — installer (AU and/or VST3).
- `MidiShip-Link-Host-1.0.0.zip` — bundles for manual install, user guide (PDF), licences.
- `MidiShip_LinkHost.midiremote` — Cubase MIDI Remote script (MIDI Remote Manager → Import Script).

**Note:** the build is ad-hoc signed and not notarized. Open the .pkg with right-click → Open, or run
`xattr -dr com.apple.quarantine MidiShip-Link-Host-1.0.0.pkg`.

Licence: AGPL-3.0-or-later. Third-party components: see THIRD_PARTY_NOTICES.md.
