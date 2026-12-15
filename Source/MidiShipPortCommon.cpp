// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// MidiShipPort, both platforms: which port leads to the Cubase MIDI Remote script (chosen / learned),
// kept for all projects in Application Support (macOS) / %APPDATA% (Windows).
#include "MidiShipPort.h"

static juce::File hostPortSettingsFile()
{
    const auto env = juce::SystemStats::getEnvironmentVariable ("LINKHOST_SETTINGS_DIR", {});   // tests
    auto dir = env.isNotEmpty() ? juce::File (env)
                                : juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                 #if JUCE_MAC
                                   .getChildFile ("Application Support/MidiShip/LinkHost");
                                 #else
                                   .getChildFile ("MidiShip/LinkHost");
                                 #endif
    dir.createDirectory();
    return dir.getChildFile ("cubase-port.xml");
}

void MidiShipPort::loadHostPortSettings()
{
    if (auto x = juce::XmlDocument::parse (hostPortSettingsFile()))
    {
        std::lock_guard<std::mutex> g (lock);
        hostChoice  = x->getStringAttribute ("choice");
        hostLearned = x->getStringAttribute ("learned");
    }
}

void MidiShipPort::saveHostPortSettings()
{
    juce::XmlElement x ("CubasePort");
    {
        std::lock_guard<std::mutex> g (lock);
        x.setAttribute ("choice", hostChoice);
        x.setAttribute ("learned", hostLearned);
    }
    x.writeTo (hostPortSettingsFile());
}

juce::String MidiShipPort::getHostPortName() const
{
    std::lock_guard<std::mutex> g (lock);
    return hostLearned;
}

juce::String MidiShipPort::getHostPortChoice() const
{
    std::lock_guard<std::mutex> g (lock);
    return hostChoice;
}

void MidiShipPort::setHostPortChoice (const juce::String& name)
{
    {
        std::lock_guard<std::mutex> g (lock);
        hostChoice = name;
        if (name.isNotEmpty()) hostLearned = name;
    }
    saveHostPortSettings();
    rescanHostPort();
}
