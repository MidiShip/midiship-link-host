// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// REAPER VST3 extension (IReaperHostApplication, see JUCE examples/Plugins/extern/reaper_vst3_interfaces.h):
// the plug-in asks REAPER whether its own track is selected, and reaches the other FX on its track
// (instrument source "DAW instrument", DawInstrument.h).
#include "PluginProcessor.h"
#include "DawInstrument.h"

JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wshadow-field-in-constructor", "-Wnon-virtual-dtor", "-Wpragma-pack",
                                     "-Wzero-as-null-pointer-constant", "-Wunused-parameter")
#include <pluginterfaces/base/ftypes.h>
#include <pluginterfaces/base/funknown.h>

namespace reaper
{
    using namespace Steinberg;

    class IReaperHostApplication : public FUnknown   // REAPER 5.02+
    {
    public:
        virtual void* PLUGIN_API getReaperApi (CStringA funcname) = 0;
        virtual void* PLUGIN_API getReaperParent (uint32 w) = 0;   // track (=1), take (=2), project (=3), ...
        virtual void* PLUGIN_API reaperExtended (uint32 call, void* parm1, void* parm2, void* parm3) = 0;
        static const FUID iid;
    };
    DECLARE_CLASS_IID (IReaperHostApplication, 0x79655E36, 0x77EE4267, 0xA573FEF7, 0x4912C27C)
    DEF_CLASS_IID (IReaperHostApplication)
}
JUCE_END_IGNORE_WARNINGS_GCC_LIKE

void LinkHostProcessor::setIHostApplication (Steinberg::FUnknown* host)
{
    if (host == nullptr) return;
    void* obj = nullptr;
    if (host->queryInterface (reaper::IReaperHostApplication::iid, &obj) == Steinberg::kResultOk && obj != nullptr)
    {
        reaperHost = obj;
        reaperIsTrackSelected = reinterpret_cast<bool (*) (void*)> (
            static_cast<reaper::IReaperHostApplication*> (obj)->getReaperApi ("IsTrackSelected"));
    }
}

bool LinkHostProcessor::followReaperSelection()
{
    if (reaperHost == nullptr || reaperIsTrackSelected == nullptr) return false;
    if (! followTrack.load()) return true;
    void* track = static_cast<reaper::IReaperHostApplication*> (reaperHost)->getReaperParent (1);
    if (track == nullptr) return true;
    const bool sel = reaperIsTrackSelected (track);
    // selected now (or selected while nobody drives yet): this track takes the hardware
    if (sel && ! reaperWasSelected)
    {
        port->claimOwner (this);
        debugText ("REAPER track \"" + trackName + "\" selected -> drive");
    }
    reaperWasSelected = sel;
    return true;
}

bool LinkHostProcessor::makeReaperFxApi (ReaperFxApi& a)
{
    if (dawApiForTest != nullptr) { a = *dawApiForTest; return a.valid(); }
    if (reaperHost == nullptr) return false;
    auto* h = static_cast<reaper::IReaperHostApplication*> (reaperHost);
    a.track = h->getReaperParent (1);
    const auto get = [h] (auto& fn, const char* name) { fn = reinterpret_cast<std::remove_reference_t<decltype (fn)>> (h->getReaperApi (name)); };
    get (a.TrackFX_GetCount, "TrackFX_GetCount");
    get (a.TrackFX_GetFXName, "TrackFX_GetFXName");
    get (a.TrackFX_GetFXGUID, "TrackFX_GetFXGUID");
    get (a.guidToString, "guidToString");
    get (a.TrackFX_GetNumParams, "TrackFX_GetNumParams");
    get (a.TrackFX_GetParamName, "TrackFX_GetParamName");
    get (a.TrackFX_GetParamNormalized, "TrackFX_GetParamNormalized");
    get (a.TrackFX_SetParamNormalized, "TrackFX_SetParamNormalized");
    get (a.TrackFX_GetFormattedParamValue, "TrackFX_GetFormattedParamValue");
    get (a.TrackFX_Show, "TrackFX_Show");
    get (a.GetLastTouchedFX, "GetLastTouchedFX");
    get (a.GetMediaTrackInfo_Value, "GetMediaTrackInfo_Value");
    return a.valid();
}
