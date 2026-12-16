// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// "DAW instrument" mode: nothing is hosted inside Link Host. Instead a proxy AudioPluginInstance exposes
// the parameters of the other plug-ins on the same DAW track (REAPER: TrackFX_* API) as if they were the
// hosted synth's parameters. The rest of Link Host (binding by parameter ID, echo protection, Learn,
// motors) works unchanged:
//   * setValue (any thread, also audio) only stores the value; the message thread writes it to the DAW.
//   * getValue returns a cache that the message thread refreshes ~30 times a second for watched parameters
//     (those Link Host reads or writes), and reports changes through the normal parameter listeners.
//   * Learn: the parameter last touched in the DAW (GetLastTouchedFX) is reported as changed.
//   * When the track's FX list changes, onStructureChanged is called and the owner builds a new proxy.
// Parameter ID = "<FX GUID>:<parameter index>", so bindings survive reordering the FX.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <functional>

class MidiShipPort;

// Plain function table, filled from the REAPER API (ReaperHost.cpp) or by a test stub.
struct ReaperFxApi
{
    void* track = nullptr;   // MediaTrack*
    int    (*TrackFX_GetCount) (void* tr) = nullptr;
    bool   (*TrackFX_GetFXName) (void* tr, int fx, char* buf, int sz) = nullptr;
    void*  (*TrackFX_GetFXGUID) (void* tr, int fx) = nullptr;
    void   (*guidToString) (const void* g, char* dest) = nullptr;   // dest >= 64 bytes
    int    (*TrackFX_GetNumParams) (void* tr, int fx) = nullptr;
    bool   (*TrackFX_GetParamName) (void* tr, int fx, int p, char* buf, int sz) = nullptr;
    double (*TrackFX_GetParamNormalized) (void* tr, int fx, int p) = nullptr;
    bool   (*TrackFX_SetParamNormalized) (void* tr, int fx, int p, double v) = nullptr;
    bool   (*TrackFX_GetFormattedParamValue) (void* tr, int fx, int p, char* buf, int sz) = nullptr;
    void   (*TrackFX_Show) (void* tr, int fx, int flag) = nullptr;            // optional
    bool   (*GetLastTouchedFX) (int* track, int* fx, int* p) = nullptr;       // optional (Learn)
    double (*GetMediaTrackInfo_Value) (void* tr, const char* parm) = nullptr; // optional (Learn: track number)

    bool valid() const
    {
        return track != nullptr && TrackFX_GetCount && TrackFX_GetFXName && TrackFX_GetFXGUID && guidToString
            && TrackFX_GetNumParams && TrackFX_GetParamName && TrackFX_GetParamNormalized && TrackFX_SetParamNormalized;
    }
};

class DawTrackInstrument : public juce::AudioPluginInstance, private juce::Timer
{
public:
    static constexpr const char* kFormatName = "DAW";

    explicit DawTrackInstrument (const ReaperFxApi&);
    ~DawTrackInstrument() override;

    std::function<void()> onStructureChanged;   // message thread: the track's FX list changed
    void setLearning (bool on) noexcept         { learning = on; }
    int  getNumFx() const noexcept              { return (int) fxList.size(); }
    juce::String fxNameForParam (int index) const;
    void showFxWindowForParam (int index);       // opens the DAW window of that FX
    void pumpNow()                               { timerCallback(); }   // tests

    // AudioPluginInstance
    void fillInPluginDescription (juce::PluginDescription&) const override;
    const juce::String getName() const override  { return "Track FX"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override            { return true; }
    bool producesMidi() const override           { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override              { return false; }
    int getNumPrograms() override                { return 1; }
    int getCurrentProgram() override             { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

private:
    struct Fx { juce::String guid, name; int index = 0, firstParam = 0, numParams = 0; };
    class Param;
    friend class Param;

    void timerCallback() override;
    juce::String structureKey() const;
    int fxIndexFor (const Param&) const;

    ReaperFxApi api;
    std::vector<Fx> fxList;
    std::vector<Param*> params;
    juce::String builtKey;
    std::atomic<bool> learning { false };
    int lastTouched[3] { -1, -1, -1 };
    int tick = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DawTrackInstrument)
};

// Cubase: a plug-in cannot reach the other plug-ins of a track. The MIDI Remote script maps the selected
// track's Quick Controls 1..5 to five controls on the "MidiShip Host Select" port; this proxy exposes them
// as parameters "Quick Control 1..5": our value goes out as pitch bend (channel k+1, 14 bit), the host's value
// comes back as SysEx F0 7D 4D 53 51 k hi lo F7 (MidiShipPort::feedbackValue).
class CubaseQuickControls : public juce::AudioPluginInstance, private juce::Timer
{
public:
    static constexpr int kNum = 5;
    explicit CubaseQuickControls (MidiShipPort&);
    ~CubaseQuickControls() override;
    void pumpNow() { timerCallback(); }

    void fillInPluginDescription (juce::PluginDescription&) const override;
    const juce::String getName() const override  { return "Quick Controls"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override            { return true; }
    bool producesMidi() const override           { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override              { return false; }
    int getNumPrograms() override                { return 1; }
    int getCurrentProgram() override             { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}

private:
    class Param;
    void timerCallback() override;
    MidiShipPort& port;
    Param* qc[kNum] {};
    uint32_t seenSeq[kNum] {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CubaseQuickControls)
};
