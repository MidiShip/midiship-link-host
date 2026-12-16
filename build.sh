#!/bin/bash
# Copyright (c) 2026 MidiShip
# SPDX-License-Identifier: AGPL-3.0-or-later
# Builds MidiShip Link Host (AU instrument + VST3 Instrument) with Xcode. Needs Xcode and CMake (brew install cmake).
# JUCE 9.0.7 is downloaded automatically (FetchContent). To reuse an existing copy:
#   JUCE_DIR=/path/to/JUCE ./build.sh
set -euo pipefail
cd "$(dirname "$0")"
EXTRA=()
if [ -n "${JUCE_DIR:-}" ]; then EXTRA+=("-DFETCHCONTENT_SOURCE_DIR_JUCE=$JUCE_DIR"); fi
cmake -B build -G Xcode "${EXTRA[@]+"${EXTRA[@]}"}"
cmake --build build --config Release --target MidiShipLinkHost_AU MidiShipLinkHost_VST3 MidiShipLinkHostFX_AU LinkHostScanner -- -quiet

# VST3 scan helper (separate process) -> Contents/Resources of each bundle
SCANNER="build/LinkHostScanner_artefacts/Release/LinkHostScanner"
ART="build/MidiShipLinkHost_artefacts/Release"
for b in "$HOME/Library/Audio/Plug-Ins/Components/MidiShip Link Host.component" \
         "$HOME/Library/Audio/Plug-Ins/VST3/MidiShip Link Host.vst3" \
         "$ART/AU/MidiShip Link Host.component" "$ART/VST3/MidiShip Link Host.vst3"; do
    [ -d "$b" ] && mkdir -p "$b/Contents/Resources" && cp "$SCANNER" "$b/Contents/Resources/"
done

# ad-hoc signature (Logic will not load unsigned AUs on Apple silicon)
FX="$HOME/Library/Audio/Plug-Ins/Components/MidiShip Link Host (MIDI FX).component"
[ -e "$FX" ] && codesign --force -s - "$FX"
for b in "$HOME/Library/Audio/Plug-Ins/Components/MidiShip Link Host.component" \
         "$HOME/Library/Audio/Plug-Ins/VST3/MidiShip Link Host.vst3"; do
    [ -e "$b" ] && codesign --force -s - "$b/Contents/Resources/LinkHostScanner" && codesign --force -s - "$b"
done
echo
echo "Installed: ~/Library/Audio/Plug-Ins/Components/MidiShip Link Host.component"
echo "             ~/Library/Audio/Plug-Ins/VST3/MidiShip Link Host.vst3"
echo "             ~/Library/Audio/Plug-Ins/Components/MidiShip Link Host (MIDI FX).component"
killall -9 AudioComponentRegistrar 2>/dev/null || true
auval -v aumu Mshh Mshp | tail -5
auval -v aumi Mshm Mshp | tail -5
