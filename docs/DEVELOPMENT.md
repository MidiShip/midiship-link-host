# MidiShip Link Host — development

## Building from source
Requirements: Xcode and CMake (`brew install cmake`). JUCE 9.0.7 is downloaded automatically by CMake
(`JUCE_DIR=/path/to/JUCE ./build.sh` uses an existing copy).

```bash
./build.sh     # AU + VST3 + scanner helper, ad-hoc signed, installed to ~/Library/Audio/Plug-Ins, runs auval
./release.sh   # universal release build: release/MidiShip-Link-Host-<version>.pkg and .zip, PDF guide
```

`build.sh` copies the scanner helper (`LinkHostScanner`) into `Contents/Resources` of each bundle and runs
`auval -v aumu Mshh Mshp`.

## Tests
Console test without a DAW (hosts Apple DLSMusicDevice; `LINKHOST_LOAD=Zebra3` loads any VST3 instrument by name):

```bash
cmake --build build --config Release --target LinkHostTest
build/LinkHostTest_artefacts/Release/LinkHostTest
LINKHOST_JUMP=1 build/LinkHostTest_artefacts/Release/LinkHostTest   # timeline-jump / synth-knob motor tests
```

Always build the test with `--config Release` (the default Xcode configuration is Debug).

## Debug log
Release builds contain no logging code and write nothing except the plug-in list cache and blacklist in
`~/Library/Application Support/MidiShip/LinkHost/`.

The debug log exists only in Debug builds or when configured with `cmake -B build -DMIDISHIP_HOST_DEBUG=ON`.
In such a build, `touch /tmp/midiship-link-host-debug` enables `/tmp/midiship-link-host.log`: every motor target
is logged with its source (A automation/GUI, F synth, I start/preset, D deferred settle, R resend, P after stop,
V screen keep). Remove the file to turn logging off.

## Device protocol
See [SYSEX.md](../SYSEX.md).
