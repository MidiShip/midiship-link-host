# MidiShip Link Host 1.0.1

**What's new**
- Runs on older Macs: macOS 10.13 or later on Intel (Apple silicon: macOS 11 or later).
- Device communication uses classic CoreMIDI (MIDI 1.0), the same on every macOS version.
- English user interface.
- The instrument window opens automatically after *Load instrument* / *Replace instrument*.
- Cubase: reliable follow of the selected track (exact track name; track colour tells apart tracks with the same name).
  Re-import the updated `MidiShip_LinkHost.midiremote`.
- Release builds write no log files.
- User guide in English and Russian.

**Assets**
- `MidiShip-Link-Host-1.0.1.pkg` — installer (AU and/or VST3).
- `MidiShip-Link-Host-1.0.1.zip` — bundles for manual install, user guides (EN/RU, PDF), licences.
- `MidiShip_LinkHost.midiremote` — Cubase MIDI Remote script (MIDI Remote Manager → Import Script; Cubase 12+).

**Note:** ad-hoc signed, not notarized. Open the .pkg with right-click → Open, or run
`xattr -dr com.apple.quarantine MidiShip-Link-Host-1.0.1.pkg`.

---

**Что нового (кратко):** работает на Intel-Mac с macOS 10.13+ (Apple silicon — 11+); классический CoreMIDI;
интерфейс на английском; окно синта открывается само после загрузки; надёжное следование за треком в Cubase
(переимпортируйте `MidiShip_LinkHost.midiremote`); релизная сборка не пишет логов; руководство на английском и русском.
