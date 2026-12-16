# MidiShip Link Host — changelog

## 1.2.0
* **Instrument source** (right-click, REAPER and Cubase): *Hosted plug-in* (as before) or *DAW instrument* —
  MidiShip-M controls an instrument that runs in the DAW itself:
  * REAPER: any plug-in on the same track, both directions, Learn by touching a knob, bindings survive moving FX;
  * Cubase/Nuendo: Quick Controls 1–5 of the selected track through the MIDI Remote script; fader touch goes to
    Cubase (automation Touch / Latch);
  * Logic Pro: new **MidiShip Link Host (MIDI FX)** component for the MIDI FX slot — faders send CCs into the instrument.
* **Cubase link through MidiShip-M itself** (firmware 1.7+): the device's second USB MIDI port *MidiShip-M Host*
  (Windows: *MIDIIN2 / MIDIOUT2 (MidiShip-M)*) carries the MIDI Remote script; the device relays it to Link Host.
  No loopMIDI / IAC bus. With older firmware a virtual port of any name still works (found automatically).
  Updated MIDI Remote script: detects the Host port; announces itself on start and answers the plug-in's query
  (no constant traffic).
* **Simpler menus:** no Settings submenu. Device port, Cubase link, follow selected track and timing are automatic
  (choices saved by older versions are ignored); the fader menu is Bind / Learn / Unbind; CC numbers, 14-bit CC,
  Send All CC and the Info screen are on the controller in the window (hold the encoder / click it 10 times).
  The Wi-Fi copy of the CC assignments is gone (USB SysEx writes them).
* Fix: a fader moved by hand on a track did not return to that track's value when the track was selected again.
* Fix (Logic): an automation jump (0 → max) right after the device reported its fader was lost; the motor stayed.
* REAPER: selecting an idle track (not armed, transport stopped) now moves the motors. Track follow needs the
  VST3 version (REAPER gives the AU version no track info; the Info screen says "REAPER AU: use VST3").
* Windows: Cubase script messages are read with WinMM directly (SysEx reassembled); virtual ports and the Host port
  are never taken for MidiShip-M.

## 1.1.0 (beta)
* **Windows 10/11 (64-bit), VST3** — first beta. Installer (Inno Setup) built by GitHub Actions.
  Cubase track follow through a loopMIDI / Windows MIDI Services port "MidiShip Host Select"; REAPER as on the Mac.
* macOS build unchanged (CoreMIDI); the device connection is now behind a platform interface.

## 1.0.2
* Opening the Link Host window in the DAW also opens the loaded instrument's window (at its last position);
  closing Link Host closes it. Settings → *Open instrument window with plug-in* (on by default).

## 1.0.1
* Runs on older Macs: macOS 10.13 or later on Intel (Apple silicon: macOS 11 or later).
* Device communication uses classic CoreMIDI (MIDI 1.0), the same on every macOS version.
* English user interface.
* The instrument window opens automatically after *Load instrument* / *Replace instrument*.
* Cubase: reliable follow of the selected track (exact track name, track colour for tracks with the same name).

## 1.0.0 (2026-12-11)
First release.
* Instrument plug-in (AU `aumu Mshh Mshp`, VST3 Instrument) that hosts any AU/VST3 synth.
* The 4 faders and the encoder of MidiShip-M bind directly to synth parameters (searchable list or Learn),
  host automation Fader 1…4 / Encoder; a knob in the synth window moves the motors smoothly.
* The window is the controller itself; everything is on right-click. The screen shows the synth name under the
  preset and, under each control, the synth parameter name or CC number; a control waiting for Learn blinks.
* 10 presets with their own bindings, 14-bit CC, touch notes, Touch/Latch, follow selected track
  (Logic: own Mackie surface "MidiShip Link Host Surface"; Cubase: MIDI Remote script
  `MidiShip_LinkHost.midiremote`; REAPER).
* VST3 scanning in a separate process (a crashing plug-in does not take down the DAW and is blacklisted).
* One motor target per timeline jump (synth echo protection); the screen does not jump to the encoder on automation.
* MidiShip-M firmware 1.6 recommended (1.5.5 or later works).
