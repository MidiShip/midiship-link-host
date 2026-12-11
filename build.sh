#!/bin/bash
# Copyright (c) 2026 MidiShip
# SPDX-License-Identifier: AGPL-3.0-or-later
# Сборка MidiShip Link Host (AU instrument + VST3 Instrument) через Xcode. Нужны: Xcode, CMake (brew install cmake).
# JUCE 9.0.7 скачивается автоматически (FetchContent). Чтобы не качать заново, можно указать готовую копию:
#   JUCE_DIR=/path/to/JUCE ./build.sh
set -euo pipefail
cd "$(dirname "$0")"
EXTRA=()
if [ -n "${JUCE_DIR:-}" ]; then EXTRA+=("-DFETCHCONTENT_SOURCE_DIR_JUCE=$JUCE_DIR"); fi
cmake -B build -G Xcode "${EXTRA[@]+"${EXTRA[@]}"}"
cmake --build build --config Release --target MidiShipLinkHost_AU MidiShipLinkHost_VST3 LinkHostScanner -- -quiet

# помощник сканирования VST3 (отдельный процесс) -> Contents/Resources каждого бандла
SCANNER="build/LinkHostScanner_artefacts/Release/LinkHostScanner"
ART="build/MidiShipLinkHost_artefacts/Release"
for b in "$HOME/Library/Audio/Plug-Ins/Components/MidiShip Link Host.component" \
         "$HOME/Library/Audio/Plug-Ins/VST3/MidiShip Link Host.vst3" \
         "$ART/AU/MidiShip Link Host.component" "$ART/VST3/MidiShip Link Host.vst3"; do
    [ -d "$b" ] && mkdir -p "$b/Contents/Resources" && cp "$SCANNER" "$b/Contents/Resources/"
done

# ad-hoc подпись (Logic не грузит неподписанные AU на Apple silicon)
for b in "$HOME/Library/Audio/Plug-Ins/Components/MidiShip Link Host.component" \
         "$HOME/Library/Audio/Plug-Ins/VST3/MidiShip Link Host.vst3"; do
    [ -e "$b" ] && codesign --force -s - "$b/Contents/Resources/LinkHostScanner" && codesign --force -s - "$b"
done
echo
echo "Установлено: ~/Library/Audio/Plug-Ins/Components/MidiShip Link Host.component"
echo "             ~/Library/Audio/Plug-Ins/VST3/MidiShip Link Host.vst3"
killall -9 AudioComponentRegistrar 2>/dev/null || true
auval -v aumu Mshh Mshp | tail -5
