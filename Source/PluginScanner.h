// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// Список инструментов для MidiShip Link Host. Один объект на процесс (SharedResourcePointer).
//  * AU (aumu) — перечисляются через AudioComponent API без создания экземпляров: быстро, без падений,
//    работает и в песочнице Logic (AUHostingService), список всегда свежий.
//  * VST3 — сканирование только по кнопке, в фоновом потоке, в этом же процессе (отдельный процесс в
//    песочнице хоста недоступен). Результат кешируется в
//    ~/Library/Application Support/MidiShip/LinkHost/plugins.xml. Файл, на котором хост упал во время
//    сканирования, попадает в чёрный список (dead man's pedal) и больше не открывается.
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

    // AU-инструменты (свежий список) + VST3-инструменты из кеша. Без самого Link Host. Message thread.
    juce::Array<juce::PluginDescription> getInstruments();

    void startVst3Scan();                 // фон; по окончании sendChangeMessage()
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

    juce::KnownPluginList list;           // только VST3 (AU не кешируем)
    std::atomic<float> progress { 0.0f };
    juce::CriticalSection nameLock;
    juce::String currentName;
    bool vst3ScannedOnce = false;

    JUCE_DECLARE_NON_COPYABLE (PluginScanner)
};
