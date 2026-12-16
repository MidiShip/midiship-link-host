# MidiShip Link Host 1.2.0

**What's new**
- **DAW instruments** (right-click → *Instrument source*): besides a synth hosted inside Link Host, MidiShip-M can
  control an instrument that runs in the DAW itself — REAPER: any plug-in on the same track; Cubase: Quick Controls
  1–5 of the selected track (with fader touch for Touch / Latch automation); Logic Pro: the new
  **MidiShip Link Host (MIDI FX)** in the MIDI FX slot sends the faders as CCs into the instrument.
- **Cubase without loopMIDI / IAC.** With MidiShip-M firmware **1.7** the Cubase MIDI Remote script uses the
  device's second USB port **MidiShip-M Host** (Windows: *MIDIIN2 / MIDIOUT2 (MidiShip-M)*), and Link Host finds the
  link by itself. Re-import the updated `MidiShip_LinkHost.midiremote` and add the surface again. With older
  firmware a virtual port (IAC / loopMIDI, any name) still works.
- **Simpler menus.** The Settings submenu is gone: the device port, the Cubase link, following the selected track and
  the timing are automatic. Right-click a fader: Bind / Learn / Unbind. CC numbers, 14-bit CC, Send All CC and the
  Info screen are on the controller in the window, as on the hardware (hold the encoder / click it 10 times).
- **Windows 10/11 (VST3)** installer: `MidiShip-Link-Host-1.2.0-Windows-Setup.exe`.
- Fixes: motors return to a track's values after the faders were moved by hand on it; Logic automation jumps right
  after touching a fader; REAPER moves the motors when an idle track is selected (use the **VST3** version in REAPER).

**Mac tip:** after updating the firmware to 1.7, if *MidiShip-M Host* does not appear, unplug the controller, delete
the grey *MidiShip-M* icons in Audio MIDI Setup → Window → Show MIDI Studio and plug it in again.

**Assets**
- `MidiShip-Link-Host-1.2.0.pkg` — macOS installer (AU instrument, AU MIDI FX, VST3).
- `MidiShip-Link-Host-1.2.0.zip` — bundles for manual install, user guides (EN/RU, PDF), licences.
- `MidiShip-Link-Host-1.2.0-Windows-Setup.exe` — Windows installer (attached by the build).
- `MidiShip_LinkHost.midiremote` — Cubase MIDI Remote script (updated).

Requirements: macOS 10.13+ (Intel) or 11+ (Apple silicon), Windows 10/11 64-bit; MidiShip-M controller,
firmware 1.7 recommended (1.5.5+ works). Not notarized / not code-signed: on the Mac open the .pkg with
right-click → Open; on Windows click *More info → Run anyway* in SmartScreen.

---

# MidiShip Link Host 1.2.0 — что нового

- **Инструменты DAW** (правый клик → *Instrument source*): кроме синта внутри Link Host, MidiShip-M может управлять
  инструментом в самой DAW — REAPER: любой плагин на том же треке; Cubase: Quick Controls 1–5 выбранного трека
  (с касанием фейдеров для автоматики Touch / Latch); Logic Pro: новый **MidiShip Link Host (MIDI FX)** в слоте
  MIDI FX шлёт фейдеры как CC в инструмент.
- **Cubase без loopMIDI и IAC.** С прошивкой MidiShip-M **1.7** скрипт MIDI Remote работает через второй USB-порт
  прибора **MidiShip-M Host** (в Windows — *MIDIIN2 / MIDIOUT2 (MidiShip-M)*), Link Host находит связь сам.
  Импортируйте обновлённый `MidiShip_LinkHost.midiremote` и добавьте поверхность заново. Со старой прошивкой
  по-прежнему работает виртуальный порт (IAC / loopMIDI, любое имя).
- **Простое меню.** Подменю Settings больше нет: порт прибора, связь с Cubase, следование за выбранным треком и
  тайминг — автоматически. Правый клик по фейдеру: Bind / Learn / Unbind. Номера CC, 14-bit CC, Send All CC и экран
  Info — на контроллере в окне, как на приборе (удержание энкодера / 10 кликов).
- **Windows 10/11 (VST3)**: установщик `MidiShip-Link-Host-1.2.0-Windows-Setup.exe`.
- Исправления: моторы возвращаются к значениям трека, если на нём двигали фейдеры рукой; прыжки автоматики в Logic
  сразу после касания фейдера; в REAPER моторы встают при выборе неактивного трека (в REAPER — **VST3**-версия).

**Совет для Mac:** если после обновления прошивки до 1.7 порт *MidiShip-M Host* не появился — отсоедините пульт,
удалите серые значки *MidiShip-M* в Audio MIDI Setup → Window → Show MIDI Studio и подключите снова.

Требования: macOS 10.13+ (Intel) или 11+ (Apple silicon), Windows 10/11 64-bit; пульт MidiShip-M, рекомендуется
прошивка 1.7 (работает с 1.5.5+). Без нотаризации и подписи: на Mac .pkg — правый клик → «Открыть»; в Windows в
SmartScreen — «Подробнее → Выполнить в любом случае».
