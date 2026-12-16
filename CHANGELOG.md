# MidiShip Link Host — changelog

## 1.2.0
* **Instrument source** (right-click): *Hosted plug-in* (as before) or *DAW instrument* — MidiShip-M controls an
  instrument that runs in the DAW itself:
  * REAPER: any plug-in on the same track, both directions, Learn by touching a knob, bindings survive moving FX;
  * Logic Pro: new **MidiShip Link Host (MIDI FX)** component for the MIDI FX slot — faders send CCs into the instrument;
  * Cubase/Nuendo: Quick Controls 1–5 of the selected track through the MIDI Remote script (updated script).
* Windows: the device name "MidiShip" no longer matches the "MidiShip Host Select" port.
* Logic: an automation jump (0 → max) right after the device reported its fader was lost and the motor stayed;
  it is now sent as soon as the fader is free.
* REAPER: selecting an idle track (not armed, transport stopped — REAPER does not process it) now moves the motors.
* Fix: a fader moved by hand on a track did not return to that track's value when the track was selected again
  (the hand's last value was still taken as an echo); moving a fader in the window "fixed" it.
* Simpler menus: the Settings submenu is gone. Device port, Cubase link, follow selected track and timing are
  automatic (old saved choices are ignored); the fader menu is Bind / Learn / Unbind; CC numbers, 14-bit CC,
  Send All CC and Info stay on the controller itself (hold the encoder / 10 clicks).
* Cubase link through MidiShip-M itself: firmware with the Host port (second USB MIDI port "MidiShip-M Host",
  firmware-proposal/host-port.patch) relays between the Cubase script and Link Host — no loopMIDI / IAC bus.
  Link Host uses it automatically (Auto); the MIDI Remote script detects the Host port.
* Windows: the Cubase script port is read with WinMM directly (own SysEx buffers, SysEx reassembled):
  track selection and Quick Control values from Cubase did not reach the plug-in through loopMIDI.
* Windows: virtual ports (IAC, loopMIDI, the Cubase script port) are never taken for MidiShip-M.
* Info screen diagnostics of the Cubase port (CB:on/off, messages, SysEx, script messages).
* REAPER on macOS: track follow works with the VST3 version only (REAPER gives the AU version no track info);
  the Info screen shows "REAPER AU: use VST3".
* The Cubase script no longer sends its signal every 2 s: 3 times when it starts, then only when the plug-in asks
  (on start-up with a known port, on Rescan). The query goes only to virtual ports / IAC buses, never to the device.
* Cubase Quick Controls: fader touch goes to Cubase (automation Touch / Latch). Updated MIDI Remote script.
* The port to the Cubase script may have any name (IAC, loopMIDI, Windows MIDI Services): found by the script's
  beacon and remembered; Settings → *Cubase link port* (Auto / port / Rescan). Updated MIDI Remote script.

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
