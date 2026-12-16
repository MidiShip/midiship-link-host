// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DawInstrument.h"
#include "MidiShipPort.h"

//==============================================================================
class DawTrackInstrument::Param : public juce::HostedAudioProcessorParameter
{
public:
    Param (DawTrackInstrument& o, int fxSlot, int p, juce::String fxGuid, juce::String nm, float v)
        : owner (o), fx (fxSlot), index (p), guid (std::move (fxGuid)), name (std::move (nm)), value (v) {}

    juce::String getParameterID() const override  { return guid + ":" + juce::String (index); }
    float getValue() const override               { watched = true; return value.load(); }
    void setValue (float v) override               // any thread
    {
        watched = true;
        value = juce::jlimit (0.0f, 1.0f, v);
        written = value.load();
        dirty = true;
    }
    float getDefaultValue() const override        { return 0.0f; }
    juce::String getName (int maxLen) const override { return name.substring (0, maxLen); }
    juce::String getLabel() const override         { return {}; }
    float getValueForText (const juce::String& t) const override { return t.getFloatValue(); }
    juce::String getText (float v, int maxLen) const override
    {
        // the DAW formats only the current value (message thread)
        auto& a = owner.api;
        if (std::abs (v - value.load()) < 1.0e-6f && a.TrackFX_GetFormattedParamValue != nullptr
            && juce::MessageManager::getInstance()->isThisTheMessageThread())
        {
            const int f = owner.fxIndexFor (*this);
            char buf[128] {};
            if (f >= 0 && a.TrackFX_GetFormattedParamValue (a.track, f, index, buf, (int) sizeof (buf)) && buf[0] != 0)
                return juce::String::fromUTF8 (buf).substring (0, maxLen);
        }
        return juce::String (juce::roundToInt (v * 100.0f)) + " %";
    }

    DawTrackInstrument& owner;
    const int fx, index;              // fx = slot in owner.fxList
    const juce::String guid, name;
    std::atomic<float> value;
    std::atomic<float> written { -1.0f };
    std::atomic<bool> dirty { false };
    mutable std::atomic<bool> watched { false };
};

//==============================================================================
DawTrackInstrument::DawTrackInstrument (const ReaperFxApi& a)
    : AudioPluginInstance (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      api (a)
{
    jassert (api.valid());
    builtKey = structureKey();

    char buf[256];
    const int n = api.TrackFX_GetCount (api.track);
    for (int f = 0; f < n; ++f)
    {
        buf[0] = 0;
        api.TrackFX_GetFXName (api.track, f, buf, (int) sizeof (buf));
        const auto fxName = juce::String::fromUTF8 (buf);
        if (fxName.containsIgnoreCase ("MidiShip Link Host")) continue;   // ourselves (and other Link Hosts)

        Fx fx;
        fx.name = fxName.fromFirstOccurrenceOf (": ", false, false).upToLastOccurrenceOf (" (", false, false).trim();
        if (fx.name.isEmpty()) fx.name = fxName;   // "VSTi: ReaSynth (Cockos)" -> "ReaSynth"
        char g[64] {};
        if (auto* guid = api.TrackFX_GetFXGUID (api.track, f)) api.guidToString (guid, g);
        fx.guid = juce::String (g);
        fx.index = f;
        fx.firstParam = (int) params.size();
        fx.numParams = juce::jmax (0, api.TrackFX_GetNumParams (api.track, f));
        const int slot = (int) fxList.size();
        for (int p = 0; p < fx.numParams; ++p)
        {
            buf[0] = 0;
            api.TrackFX_GetParamName (api.track, f, p, buf, (int) sizeof (buf));
            const auto pn = fx.name + ": " + juce::String::fromUTF8 (buf);
            auto* prm = new Param (*this, slot, p, fx.guid, pn, (float) api.TrackFX_GetParamNormalized (api.track, f, p));
            params.push_back (prm);
            addHostedParameter (std::unique_ptr<juce::HostedAudioProcessorParameter> (prm));
        }
        fxList.push_back (fx);
    }
    if (api.GetLastTouchedFX != nullptr) api.GetLastTouchedFX (&lastTouched[0], &lastTouched[1], &lastTouched[2]);
    startTimerHz (100);
}

DawTrackInstrument::~DawTrackInstrument()
{
    stopTimer();
}

void DawTrackInstrument::fillInPluginDescription (juce::PluginDescription& d) const
{
    d.name = d.descriptiveName = getName();
    d.pluginFormatName = kFormatName;
    d.fileOrIdentifier = "DAW:track";
    d.manufacturerName = "DAW";
    d.category = "Synth";
    d.isInstrument = true;
    d.numInputChannels = 0;
    d.numOutputChannels = 2;
    d.uniqueId = d.deprecatedUid = 0x4D534454;   // 'MSDT'
}

juce::String DawTrackInstrument::structureKey() const
{
    juce::String k;
    const int n = api.TrackFX_GetCount (api.track);
    for (int f = 0; f < n; ++f)
    {
        char g[64] {};
        if (auto* guid = api.TrackFX_GetFXGUID (api.track, f)) api.guidToString (guid, g);
        k << g << "/" << api.TrackFX_GetNumParams (api.track, f) << ";";
    }
    return k;
}

int DawTrackInstrument::fxIndexFor (const Param& p) const
{
    return juce::isPositiveAndBelow (p.fx, (int) fxList.size()) ? fxList[(size_t) p.fx].index : -1;
}

juce::String DawTrackInstrument::fxNameForParam (int index) const
{
    if (! juce::isPositiveAndBelow (index, (int) params.size())) return {};
    return fxList[(size_t) params[(size_t) index]->fx].name;
}

void DawTrackInstrument::showFxWindowForParam (int index)
{
    if (api.TrackFX_Show == nullptr) return;
    int f = fxList.empty() ? -1 : fxList.front().index;
    if (juce::isPositiveAndBelow (index, (int) params.size())) f = fxIndexFor (*params[(size_t) index]);
    if (f >= 0) api.TrackFX_Show (api.track, f, 3);   // 3 = floating window
}

// Message thread, 100 Hz: writes every tick, reads watched parameters every 3rd tick (~33 Hz)
void DawTrackInstrument::timerCallback()
{
    // the FX list changed (added, removed, moved): the owner builds a new proxy
    if (++tick % 25 == 0 && structureKey() != builtKey)
    {
        builtKey = structureKey();
        if (onStructureChanged) { auto cb = onStructureChanged; juce::MessageManager::callAsync (cb); }
        return;
    }

    for (auto* p : params)
        if (p->dirty.exchange (false))
        {
            const int f = fxIndexFor (*p);
            if (f >= 0) api.TrackFX_SetParamNormalized (api.track, f, p->index, (double) p->written.load());
        }

    if (tick % 3 != 0) return;
    for (int i = 0; i < (int) params.size(); ++i)
    {
        auto* p = params[(size_t) i];
        if (! p->watched.load() || p->dirty.load()) continue;
        const int f = fxIndexFor (*p);
        if (f < 0) continue;
        const float v = (float) api.TrackFX_GetParamNormalized (api.track, f, p->index);
        if (std::abs (v - p->value.load()) > 1.0e-6f)
        {
            p->value = v;
            p->sendValueChangedMessageToListeners (v);
        }
    }

    // Learn: the parameter last touched in the DAW, if it belongs to this track
    if (learning.load() && api.GetLastTouchedFX != nullptr)
    {
        int t = -1, fx = -1, pr = -1;
        if (api.GetLastTouchedFX (&t, &fx, &pr) && (t != lastTouched[0] || fx != lastTouched[1] || pr != lastTouched[2]))
        {
            lastTouched[0] = t; lastTouched[1] = fx; lastTouched[2] = pr;
            const int myTrack = api.GetMediaTrackInfo_Value != nullptr
                                  ? (int) api.GetMediaTrackInfo_Value (api.track, "IP_TRACKNUMBER") : t;
            if (t == myTrack)
                for (auto& x : fxList)
                    if (x.index == fx && juce::isPositiveAndBelow (pr, x.numParams))
                    {
                        auto* p = params[(size_t) (x.firstParam + pr)];
                        p->watched = true;
                        p->value = (float) api.TrackFX_GetParamNormalized (api.track, fx, pr);
                        p->sendValueChangedMessageToListeners (p->value.load());
                    }
        }
    }
}

//==============================================================================
class CubaseQuickControls::Param : public juce::HostedAudioProcessorParameter
{
public:
    explicit Param (int k) : index (k) {}
    juce::String getParameterID() const override  { return "qc" + juce::String (index + 1); }
    float getValue() const override               { return value.load(); }
    void setValue (float v) override               { value = juce::jlimit (0.0f, 1.0f, v); dirty = true; }   // any thread
    float getDefaultValue() const override        { return 0.0f; }
    juce::String getName (int maxLen) const override { return ("Quick Control " + juce::String (index + 1)).substring (0, maxLen); }
    juce::String getLabel() const override         { return {}; }
    float getValueForText (const juce::String& t) const override { return t.getFloatValue() / 100.0f; }
    const int index;
    std::atomic<float> value { 0.0f };
    std::atomic<bool> dirty { false };
};

CubaseQuickControls::CubaseQuickControls (MidiShipPort& p)
    : AudioPluginInstance (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)), port (p)
{
    for (int k = 0; k < kNum; ++k)
    {
        qc[k] = new Param (k);
        addHostedParameter (std::unique_ptr<juce::HostedAudioProcessorParameter> (qc[k]));
        seenSeq[k] = port.feedbackSeq[k].load();
        if (const int v = port.feedbackValue[k].load(); v >= 0) qc[k]->value = (float) v / 16383.0f;
    }
    startTimerHz (100);
}

CubaseQuickControls::~CubaseQuickControls() { stopTimer(); }

void CubaseQuickControls::fillInPluginDescription (juce::PluginDescription& d) const
{
    d.name = d.descriptiveName = getName();
    d.pluginFormatName = DawTrackInstrument::kFormatName;
    d.fileOrIdentifier = "DAW:quickcontrols";
    d.manufacturerName = "DAW";
    d.category = "Synth";
    d.isInstrument = true;
    d.numOutputChannels = 2;
    d.uniqueId = d.deprecatedUid = 0x4D535143;   // 'MSQC'
}

// Message thread, 100 Hz
void CubaseQuickControls::timerCallback()
{
    for (int k = 0; k < kNum; ++k)
    {
        auto* p = qc[k];
        if (p->dirty.exchange (false))
            port.sendQuickControl (k, juce::roundToInt (p->value.load() * 16383.0f));
        const auto seq = port.feedbackSeq[k].load();
        if (seq != seenSeq[k])
        {
            seenSeq[k] = seq;
            const float v = (float) juce::jmax (0, port.feedbackValue[k].load()) / 16383.0f;
            if (std::abs (v - p->value.load()) > 1.0e-6f)
            {
                p->value = v;
                p->sendValueChangedMessageToListeners (v);
            }
        }
    }
}
