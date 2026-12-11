# MidiShip-M SysEx (plugin ↔ device)

MIDI 1.0 System Exclusive over the USB MIDI port "MidiShip-M". The plugin side is in
`Source/PluginProcessor.cpp` (`sendDeviceCommand`, `sysexFromDevice`, `syncToDevice`).
The firmware side is in `src/ms_cc.h` (`linkSysexFeed`, `linkHandle`), from firmware 1.6.
Older firmware ignores these messages and the plugin keeps working as before.

## Frame

```
F0 7D 4D 53 <cmd> <args...> F7
```

* `7D` — non-commercial manufacturer ID, `4D 53` — "MS".
* All data bytes are 7-bit (0..127).
* Preset numbers are 0..9, fader numbers 0..3, channels 0..15.

## Commands: plugin → device

| cmd  | name           | args                           | meaning |
|------|----------------|--------------------------------|---------|
| `01` | SET_FADER_CC   | preset, fader, cc              | CC of a fader in a preset (in RAM) |
| `02` | SET_ENC_CC     | preset, cc                     | encoder CC of a preset (in RAM) |
| `03` | SET_CHANNEL    | preset, ch                     | MIDI channel of a preset (in RAM) |
| `04` | SELECT_PRESET  | preset                         | make the preset current (as turning the encoder while pressed) |
| `05` | SAVE           | —                              | write the presets to flash (as "Presets Saved") and redraw the OLED |
| `06` | DUMP_REQUEST   | —                              | device answers with `46` DUMP |
| `07` | IDENTITY_REQ   | —                              | device answers with `47` IDENTITY |

The firmware should limit fader and encoder CC to 0..95 (`ENC_CC_COUNT`), as the Edit CC
screen and the web `/api/set` do.

## Replies: device → plugin

| cmd  | name     | data |
|------|----------|------|
| `46` | DUMP     | currentPreset, then for each of the 10 presets: ch, fader0 cc, fader1 cc, fader2 cc, fader3 cc, enc cc (61 bytes) |
| `47` | IDENTITY | firmware version bytes, e.g. `01 06 00` for 1.6 |

Example DUMP: `F0 7D 4D 53 46 00  00 01 0B 15 07 00  00 01 0B 15 07 00 ... F7`.

## Plugin behaviour

1. When the port connects: `07` IDENTITY_REQ, then `06` DUMP_REQUEST. If a DUMP arrives, the plugin
   takes all 10 presets and the current preset from the device (the device is the master).
   No answer (current firmware): nothing changes.
2. A change made in the plugin (OLED picker, Edit CC on the plugin, Learn, Reset, preset change)
   is sent 500 ms after the last change, not while the plugin is in Edit CC (only after "Saved"):
   for every changed preset `01` ×4, `02`, `03`; then `04` if the current preset changed; then `05` SAVE.
3. Every SysEx sent or received is written to the debug log (`/tmp/midiship-link-host.log`, when
   `/tmp/midiship-link-host-debug` exists).

## Wi-Fi path (works with the current firmware)

If the device is on Wi-Fi and its address is set in the plugin (right-click → "MidiShip-M Wi-Fi address"),
the same change is also sent as `POST http://<ip>/api/set` with
`{"presets":[{"id":p,"faders":[..4],"encoder":e,"midiChannel":c}],"currentPreset":n}`
(firmware `src/web/web_settings.h`), which writes and saves the presets on the device.
