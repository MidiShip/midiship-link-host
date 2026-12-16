# MidiShip Link Host

<img src="screenshot.png" alt="MidiShip Link Host" width="240" align="right">

An **instrument plug-in** for macOS (AU `aumu Mshh Mshp`, VST3 Instrument) that hosts any AU or VST3 synth
and binds its parameters **directly** to the four motorized faders and the encoder of the
**MidiShip-M** controller — no MIDI Learn inside the synth needed.

* Fader → synth parameter, while the host records automation of **Fader 1…4 / Encoder**
  (Touch/Latch work through the controller's touch notes).
* Synth knob, synth automation or synth preset → the motorized fader follows.

Русская версия: [README.ru.md](README.ru.md) · User guide (PDF): [English](docs/USER_GUIDE.pdf), [Русский](docs/USER_GUIDE.ru.pdf)

## Features
* Load any AU instrument (listed instantly) or VST3 instrument (scanned once, each file in a separate helper
  process — a crashing plug-in is blacklisted instead of taking down the DAW).
* The window is the controller itself; **everything is on right-click**:
  * on a fader / the encoder: *Bind synth parameter…* (searchable list), *Learn* (move a knob in the synth
    window), *Unbind*;
  * elsewhere: *Load instrument* / *Replace instrument* (by manufacturer; the instrument window opens as soon as
    it has loaded), *Show instrument window*, *Unload instrument*, *Instrument source* (REAPER / Cubase only),
    *Preset 1–10*, *Screen labels* (synth parameter name or CC number).
  * Nothing else to set: the device port, the Cubase link, following the selected track and the timing are
    automatic. CC numbers, 14-bit CC, Send All CC and the Info screen are on the controller itself, as on the
    hardware: hold the encoder (Edit CC), click it 10 times (service menu).
* Opening the Link Host window in the DAW also opens the loaded instrument's window, at its last position;
  closing Link Host closes it.
* The OLED shows the preset, the loaded synth's name and, under each fader, the bound parameter name or CC number.
  A control waiting for Learn blinks.
* 10 presets, each with its own bindings; encoder click switches presets and the motors jump to the new values.
* Echo protection: one motor target per timeline jump, smooth following of synth knobs, no screen flicker from
  encoder automation.
* Follow selected track: Logic Pro (own virtual Mackie Control surface), Cubase (MIDI Remote script), REAPER (VST3 version only).

## Requirements
* macOS 10.13 or later on Intel Macs, macOS 11 or later on Apple silicon (AU + VST3), or
* Windows 10 / 11, 64-bit (VST3).
* A MidiShip-M controller (USB MIDI). Firmware 1.7 recommended (Cubase link through the device); 1.5.5+ works.
* A DAW that hosts AU or VST3 instruments: Logic Pro, Cubase/Nuendo, REAPER, Ableton Live, …

## Installation
Download from the [Releases](../../releases) page:
* **`MidiShip-Link-Host-1.2.0.pkg`** — installs the AU and/or VST3 into `/Library/Audio/Plug-Ins`.
* or the **zip** — copy `MidiShip Link Host.component` to `~/Library/Audio/Plug-Ins/Components` and
  `MidiShip Link Host.vst3` to `~/Library/Audio/Plug-Ins/VST3`.

The release is ad-hoc signed and **not notarized**: open the .pkg with **right-click → Open**
(or System Settings → Privacy & Security → *Open Anyway*), or remove the quarantine flag:

```bash
xattr -dr com.apple.quarantine ~/Downloads/MidiShip-Link-Host-1.2.0.pkg
```

## DAW setup
### Logic Pro
1. Software Instrument track → AU Instruments → MidiShip → **MidiShip Link Host**.
2. Right-click the controller → *Load instrument* → pick a synth (its window opens); right-click a fader →
   *Bind synth parameter…*.
3. Automation lanes: **Fader 1…4, Encoder**; use Touch or Latch.
4. Follow selected track: Logic installs a Mackie Control surface on the port
   **MidiShip Link Host Surface** (Control Surfaces → Setup). Keep only one.

### Cubase / Nuendo
The MIDI Remote script (follow selected track) needs Cubase 12 or later.

1. Instrument track → **MidiShip Link Host** (VST3). Run *Scan VST3 instruments…* once from the load menu.
2. Follow selected track (optional), **MidiShip-M firmware 1.7 or newer** (its second USB port *MidiShip-M Host*; nothing else to install, Mac and Windows):
   1. Cubase → MIDI Remote Manager → **Import Script** → `MidiShip_LinkHost.midiremote`.
   2. MIDI Remote → *Add MIDI Controller Surface* → MidiShip → **MidiShip Link Host**. Ports: the device's second
      port — **MidiShip-M Host** (Windows: **MIDIIN2 (MidiShip-M)** / **MIDIOUT2 (MidiShip-M)**); Cubase usually picks
      them by itself. The main **MidiShip-M** port stays with Link Host (keep it off in Cubase).
   3. That's all: Link Host talks to the script through the device (automatic). The Info
      screen of the service menu shows `Cubase: MidiShip-M Host`.

   *Mac: the Host port does not appear after updating the firmware?* Unplug MidiShip-M, open Audio MIDI Setup →
   Window → **Show MIDI Studio**, delete the grey **MidiShip-M** icons (only those) and plug it in again — macOS
   remembered the device with one port. Still missing: restart the Mac.

   **Firmware older than 1.7 (no Host port): a virtual port.** Audio MIDI Setup → MIDI window → **IAC Driver** → *Device is
   online*, add a bus named **MidiShip Host Select**, and use it as the surface's input and output.

   The virtual port may have **any name** (IAC bus, loopMIDI, Windows MIDI Services): Link Host finds it by itself —
   the plug-in asks the virtual ports, the script answers (and also announces itself when Cubase starts), and the
   port is remembered — no constant traffic, nothing goes to the device. With the name
   *MidiShip Host Select* Cubase also picks the ports for the surface by itself; with another name choose them by hand.
   The Info screen of the service menu shows `Cubase: <port>` when the script is connected.

### REAPER
In REAPER insert the **VST3 version** (Insert → Virtual instrument → **VST3i: MidiShip Link Host**); track
selection is then followed automatically (always on). The AU version works in REAPER
with sound and the synth, but does not follow the selected track and does not support the *DAW instrument* mode:
REAPER gives AU plug-ins no access to its API. If the Info screen shows `REAPER AU: use VST3`, replace the
plug-in with the VST3 version.

## Instrument source: hosted plug-in or DAW instrument
Right-click → **Instrument source**:
* **Hosted plug-in** (default) — Link Host loads an AU/VST3 synth inside itself, as described above.
* **DAW instrument** — nothing is loaded inside; MidiShip-M controls an instrument that runs in the DAW itself.

| DAW | How | Fader → synth | Synth knob → motor |
|---|---|---|---|
| **REAPER** (Mac, Windows) | **VST3 only** (VST3i: MidiShip Link Host; the AU version cannot do this in REAPER). Put Link Host on the track **before** the synth (ReaSynth or any VSTi/effect), choose *DAW instrument*. Bind with *Bind synth parameter…* (list "Plug-in: parameter") or *Learn* (touch a knob in the plug-in's window). | yes | yes |
| **Logic Pro** | Insert **MidiShip Link Host (MIDI FX)** in the MIDI FX slot of the instrument track (Alchemy, Retro Synth, ...). The faders send CCs (preset CC numbers, 14-bit if enabled) into the instrument; assign them in the synth with MIDI Learn or in Smart Controls. | yes (CC) | **no** — Logic gives MIDI FX no access to the instrument's parameters. The motors follow the automation of Link Host's own Fader/Encoder parameters. |
| **Cubase / Nuendo** | Put Link Host on its **own** instrument track, choose *DAW instrument*. Faders 1–4 and the encoder control **Quick Controls 1–5 of the selected track** through the MIDI Remote script (port *MidiShip Host Select*). Assign the Quick Controls in Cubase (track Inspector → Quick Controls). Touch / Latch: switch the track to Write (W) and the automation mode to Touch; the hand on a fader starts writing, release stops it. | yes | yes (Quick Control value) |

In REAPER the binding is stored by the plug-in's ID and parameter number, so it survives moving the plug-ins
on the track. Audio and MIDI pass through Link Host in this mode. *Show track plug-in window* opens the
bound plug-in's window. In Cubase this mode always drives MidiShip-M (it does not follow the selected Link Host).

## Windows
1. Download **`MidiShip-Link-Host-<version>-Windows-Setup.exe`** from the Releases page and run it.
   The installer is not code-signed yet: if Windows SmartScreen appears, click **More info → Run anyway**.
   It installs `MidiShip Link Host.vst3` into `C:\Program Files\Common Files\VST3`, plus the user guides and the
   Cubase script into `C:\Program Files\MidiShip\Link Host` (Start menu → MidiShip).
2. Connect MidiShip-M. **Turn the controller off as a MIDI input/output in the DAW** (Cubase: Studio → Studio Setup →
   MIDI Port Setup, untick *Active*/*In 'All MIDI Inputs'* for MidiShip-M; REAPER: Preferences → MIDI Devices →
   disable MidiShip-M), then **restart the DAW**. On Windows a USB MIDI device can usually be opened by one
   program only, and Link Host talks to it directly. If the DAW still holds the input, the Info screen of the
   service menu (click the encoder 10 times → Info) shows *IN busy*. With older firmware the device may be listed as **TinyUSB MIDI**:
   Link Host finds it under that name too.
3. Insert **MidiShip Link Host** (VST3 instrument) and use it as on the Mac (right-click the controller).

**Cubase on Windows — follow selected track.** With MidiShip-M firmware **1.7 or newer** (Host port) nothing else is
needed: the surface uses the device's second port (*MIDIIN2 (MidiShip-M)* / *MIDIOUT2 (MidiShip-M)*), see Cubase above.
**Older firmware only:** Windows has no IAC bus, so a virtual MIDI port is needed: install the free [loopMIDI](https://www.tobias-erichsen.de/software/loopmidi.html) (or use a loopback port of
Windows MIDI Services on Windows 11) and create a port, preferably named **MidiShip Host Select** (any name works, see Cubase above). Then import
`MidiShip_LinkHost.midiremote` (MIDI Remote Manager → Import Script) and add the surface with that port as input
and output. Cubase 12 or later.

**REAPER** follows the selected track by itself. Logic Pro does not exist on Windows.

## Building from source
For developers: see [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Limitations
* REAPER: track follow and *DAW instrument* need the VST3 version; the AU version has no access to REAPER's API
  (Info screen: `REAPER AU: use VST3` — replace it with VST3i: MidiShip Link Host).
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
