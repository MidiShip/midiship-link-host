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
        hostChoice  = {};   // always automatic: a port chosen by hand in older versions is ignored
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
    if (deviceHostName.isNotEmpty() && (hostChoice.isEmpty() || hostChoice == deviceHostName)) return deviceHostName;
    return hostLearned;
}

bool MidiShipPort::hostViaDevice() const
{
    std::lock_guard<std::mutex> g (lock);
    return deviceHostName.isNotEmpty() && (hostChoice.isEmpty() || hostChoice == deviceHostName);
}

juce::String MidiShipPort::getDeviceHostPortName() const
{
    std::lock_guard<std::mutex> g (lock);
    return deviceHostName;
}

// To the script. Through the device: as an envelope the firmware unwraps onto its Host port
//   short message:  7D 4D 53 60 <status hi> <status lo> <d1> [<d2>]
//   SysEx:          7D 4D 53 61 <body>
void MidiShipPort::sendToHostScript (const uint8_t* bytes, int n)
{
    if (n <= 0) return;
    if (! hostViaDevice()) { sendToHostScriptPort (bytes, n); return; }
    uint8_t env[80];
    size_t k = 0;
    env[k++] = 0x7D; env[k++] = 0x4D; env[k++] = 0x53;
    if (bytes[0] == 0xF0)
    {
        env[k++] = 0x61;
        for (int i = 1; i < n && bytes[i] != 0xF7 && k < sizeof (env); ++i) env[k++] = bytes[i] & 0x7F;
    }
    else
    {
        if (bytes[0] < 0x80 || bytes[0] >= 0xF0) return;
        env[k++] = 0x60;
        env[k++] = (uint8_t) (bytes[0] >> 4);
        env[k++] = (uint8_t) (bytes[0] & 0x0F);
        for (int i = 1; i < n && i < 3; ++i) env[k++] = bytes[i] & 0x7F;
    }
    sendSysEx (env, k);
}

bool MidiShipPort::handleDeviceScriptSysEx (const uint8_t* d, size_t n)
{
    if (! isScriptSysEx (d, n)) return false;
    if (hostViaDevice()) handleSelectSysEx (d, n);   // with another port chosen, the device relay is ignored
    return true;
}

void MidiShipPort::handleSelectSysEx (const uint8_t* d, size_t n)
{
    if (n >= 4 && d[0] == 0x7D && d[1] == 0x4D && d[2] == 0x53 && d[3] == 0x48) { surfaceConnected = true; return; }   // beacon
    if (n >= 7 && d[0] == 0x7D && d[1] == 0x4D && d[2] == 0x53 && d[3] == 0x51 && d[4] < kFeedbackSlots)
    {
        feedbackValue[d[4]] = ((int) d[5] << 7) | d[6];      // HOST_VALUE
        feedbackSeq[d[4]].fetch_add (1);
        return;
    }
    if (n >= 4 && d[0] == 0x7D && d[1] == 0x4D && d[2] == 0x53 && d[3] == 0x50)   // SELECTED_TRACK
    {
        // <name 7-bit ASCII> [00 r_hi r_lo g_hi g_lo b_hi b_lo]
        juce::String name;
        size_t k = 4;
        for (; k < n && d[k] != 0; ++k)
            name += juce::String::charToString ((juce::juce_wchar) (d[k] >= 32 ? d[k] : ' '));
        int rgb = -1;
        if (k < n && n - k - 1 >= 6)
        {
            rgb = 0;
            for (size_t q = 0; q < 6; ++q) rgb = (rgb << 4) | (d[k + 1 + q] & 0x0F);
        }
        selectedColour = rgb;
        {
            std::lock_guard<std::mutex> g (lock);
            selectedFullName = name.trim();
        }
        haveFullName = true;
        selectMs = (int64_t) juce::Time::getMillisecondCounter();
        surfaceConnected = true;
        surfaceSeq.fetch_add (1);
    }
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

void MidiShipPort::sendQuickControl (int k, int value14)
{
    if (k < 0 || k > 15) return;
    value14 = juce::jlimit (0, 16383, value14);
    const uint8_t b[3] = { (uint8_t) (0xE0 | k), (uint8_t) (value14 & 0x7F), (uint8_t) (value14 >> 7) };
    sendToHostScript (b, 3);
}

void MidiShipPort::sendQuickControlTouch (int k, bool touched)
{
    if (k < 0 || k > 15) return;
    const uint8_t b[3] = { 0x90, (uint8_t) (0x68 + k), (uint8_t) (touched ? 127 : 0) };
    sendToHostScript (b, 3);
}
