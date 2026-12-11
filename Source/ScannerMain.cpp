// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// LinkHostScanner — помощник сканирования VST3 в отдельном процессе.
// MidiShip Link Host запускает его на каждый файл: LinkHostScanner <plugin.vst3> <out.xml>.
// Если чужой плагин падает при сканировании, падает только помощник — DAW продолжает работать,
// а файл попадает в чёрный список. Лежит в Contents/Resources бандла плагина.
#include <juce_audio_processors_headless/juce_audio_processors_headless.h>

int main (int argc, char** argv)
{
    if (argc < 3) return 2;
    juce::ScopedJuceInitialiser_GUI init;
    juce::VST3PluginFormatHeadless format;
    juce::OwnedArray<juce::PluginDescription> found;
    format.findAllTypesForFile (found, juce::String::fromUTF8 (argv[1]));
    juce::XmlElement root ("PLUGINS");
    for (auto* d : found) root.addChildElement (d->createXml().release());
    return root.writeTo (juce::File (juce::String::fromUTF8 (argv[2]))) ? 0 : 3;
}
