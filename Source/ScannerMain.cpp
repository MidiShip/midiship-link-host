// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// LinkHostScanner: VST3 scan helper in a separate process.
// MidiShip Link Host runs it for each file: LinkHostScanner <plugin.vst3> <out.xml>.
// If a third-party plug-in crashes while scanning, only the helper crashes; the DAW keeps running
// and the file goes to the blacklist. Lives in Contents/Resources of the plug-in bundle.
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
