// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// Instrument list for MidiShip Link Host. One object per process (SharedResourcePointer).
//  * AU (aumu): listed via the AudioComponent API without creating instances: fast, crash-free,
//    works in Logic's sandbox (AUHostingService), the list is always fresh.
//  * VST3: scanned only on request, on a background thread, via a helper process (in-process if the
//    host sandbox forbids the helper). The result is cached in
//    ~/Library/Application Support/MidiShip/LinkHost/plugins.xml. A file the host crashed on while
//    scanning goes to the blacklist (dead man's pedal) and is never opened again.
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

class PluginScanner : public juce::ChangeBroadcaster,
                      private juce::Thread,
                      private juce::AsyncUpdater
{
public:
    PluginScanner();
    ~PluginScanner() override;

    juce::AudioPluginFormatManager formatManager;

    // AU instruments (fresh list) + VST3 instruments from the cache, without Link Host itself. Message thread.
    juce::Array<juce::PluginDescription> getInstruments();

    void startVst3Scan();                 // background; sendChangeMessage() when done
    void cancelScan()                     { signalThreadShouldExit(); }
    bool isScanning() const               { return isThreadRunning(); }
    float scanProgress() const            { return progress.load(); }
    juce::String scanningName() const;
    bool vst3Scanned() const              { return vst3ScannedOnce; }
    int  numBlacklisted() const           { return list.getBlacklistedFiles().size(); }
    void clearBlacklist();

    static juce::File dataDir();

private:
    void run() override;
    void handleAsyncUpdate() override;
    void save();
    void load();
    static juce::Array<juce::PluginDescription> enumerateAudioUnitInstruments();

    juce::KnownPluginList list;           // VST3 only (AU is not cached)
    std::atomic<float> progress { 0.0f };
    juce::CriticalSection nameLock;
    juce::String currentName;
    bool vst3ScannedOnce = false;

    JUCE_DECLARE_NON_COPYABLE (PluginScanner)
};
