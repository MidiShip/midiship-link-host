// MidiShip Link Host console test without a DAW: processor + Apple DLSMusicDevice (on every Mac).
// Checks: synth loading, row binding, Value -> synth, synth -> Value, sound, save/restore.
#include "../Source/PluginProcessor.h"
#include "../Source/DawInstrument.h"


// ---- stub REAPER track for the "DAW instrument" test ----
namespace stubreaper
{
    struct Fx { std::string name, guid; std::vector<std::string> pn; std::vector<double> pv; };
    static std::vector<Fx> fx;
    static int lastT = 0, lastF = -1, lastP = -1;
    static int sets = 0;
    static int count (void*) { return (int) fx.size(); }
    static bool name (void*, int f, char* b, int n) { std::snprintf (b, (size_t) n, "%s", fx[(size_t) f].name.c_str()); return true; }
    static void* guid (void*, int f) { return (void*) fx[(size_t) f].guid.c_str(); }
    static void g2s (const void* g, char* d) { std::snprintf (d, 64, "%s", (const char*) g); }
    static int np (void*, int f) { return (int) fx[(size_t) f].pn.size(); }
    static bool pname (void*, int f, int p, char* b, int n) { std::snprintf (b, (size_t) n, "%s", fx[(size_t) f].pn[(size_t) p].c_str()); return true; }
    static double get (void*, int f, int p) { return fx[(size_t) f].pv[(size_t) p]; }
    static bool set (void*, int f, int p, double v) { fx[(size_t) f].pv[(size_t) p] = v; ++sets; return true; }
    static bool touched (int* t, int* f, int* p) { *t = lastT; *f = lastF; *p = lastP; return true; }
    static double info (void*, const char*) { return 1.0; }
    static std::shared_ptr<ReaperFxApi> api()
    {
        auto a = std::make_shared<ReaperFxApi>();
        static int trackObj = 0;
        a->track = &trackObj;
        a->TrackFX_GetCount = count; a->TrackFX_GetFXName = name; a->TrackFX_GetFXGUID = guid; a->guidToString = g2s;
        a->TrackFX_GetNumParams = np; a->TrackFX_GetParamName = pname; a->TrackFX_GetParamNormalized = get;
        a->TrackFX_SetParamNormalized = set; a->GetLastTouchedFX = touched; a->GetMediaTrackInfo_Value = info;
        return a;
    }
}
static int failures = 0;
static void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  OK   " : "  FAIL ") << what << std::endl;
    if (! ok) ++failures;
}

static void pump (int ms, std::function<bool()> until = nullptr)
{
    const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (juce::Time::getMillisecondCounter() < end)
    {
        juce::MessageManager::getInstance()->runDispatchLoopUntil (20);
        if (until && until()) return;
    }
}

static float render (LinkHostProcessor& p, juce::MidiBuffer midi, int blocks)
{
    juce::AudioBuffer<float> buf (2, 512);
    double sum = 0.0; int n = 0;
    for (int b = 0; b < blocks; ++b)
    {
        buf.clear();
        p.processBlock (buf, midi);
        midi.clear();
        for (int c = 0; c < 2; ++c) { sum += buf.getRMSLevel (c, 0, 512); ++n; }
    }
    return (float) (sum / juce::jmax (1, n));
}


//==============================================================================
// Fake synth for the jump test: the parameter is quantised (step 1/100, like many synths),
// and the synth reports its value asynchronously (like an AU event).
struct FakeParam : juce::HostedAudioProcessorParameter
{
    std::atomic<float> v { 0.5f };
    juce::String getParameterID() const override  { return "cutoff"; }
    float getValue() const override                { return v.load(); }
    void setValue (float nv) override
    {
        const float q = std::round (nv * 100.0f) / 100.0f;   // synth quantisation
        v = q;
        juce::MessageManager::callAsync ([this, q] { sendValueChangedMessageToListeners (q); });
    }
    float getDefaultValue() const override         { return 0.5f; }
    juce::String getName (int) const override      { return "Cutoff"; }
    juce::String getLabel() const override         { return {}; }
    float getValueForText (const juce::String& t) const override { return t.getFloatValue(); }
};

struct FakeSynth : juce::AudioPluginInstance
{
    FakeSynth() : AudioPluginInstance (BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo(), true))
    {
        addHostedParameter (std::make_unique<FakeParam>());
    }
    void fillInPluginDescription (juce::PluginDescription& d) const override
    {
        d.name = "FakeSynth"; d.pluginFormatName = "Test"; d.fileOrIdentifier = "fake"; d.isInstrument = true;
    }
    const juce::String getName() const override { return "FakeSynth"; }
    void prepareToPlay (double, int) override {}
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override { b.clear(); }
    double getTailLengthSeconds() const override { return 0; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override {}
    void setStateInformation (const void*, int) override {}
};

// Timeline jump: Value 1 jumps 0.20 -> 0.8137, then 1.5 s of "real" time (10.7 ms blocks + timer).
// reassert: the host in Read sets the automation value again every block.
static int jumpTest (bool cc14, bool reassert, float from = 0.2f, float to = 0.8137f)
{
    LinkHostProcessor p;
    p.isolatedForTest = true;       // a real MidiShip-M (if connected) takes no part
    p.followTrack = false;          // this instance always drives the device
    p.cc14 = cc14;
    p.setRateAndBufferSizeDetails (48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    p.installInstrumentForTest (std::make_unique<FakeSynth>());
    p.bindRow (0, 0);
    juce::AudioBuffer<float> buf (2, 512);
    juce::MidiBuffer midi;
    auto run = [&] (int ms, float assertValue)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
        while (juce::Time::getMillisecondCounter() < end)
        {
            if (assertValue >= 0 && std::abs (p.values[0]->get() - assertValue) > 1.0e-6f) p.values[0]->setValueNotifyingHost (assertValue);
            p.processBlock (buf, midi);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        }
    };
    p.values[0]->setValueNotifyingHost (from);
    run (800, reassert ? from : -1.0f);
    std::vector<LinkHostProcessor::MotorEvent> ev;
    p.drainMotorLog (ev);
    ev.clear();

    const double t0 = juce::Time::getMillisecondCounterHiRes();
    p.values[0]->setValueNotifyingHost (to);   // jump
    run (1500, reassert ? to : -1.0f);
    p.drainMotorLog (ev);
    int n = 0;
    std::cout << "  jump " << (cc14 ? "14-bit" : "7-bit") << (reassert ? ", host re-asserts value" : ", flat automation") << ":";
    for (auto& e : ev)
        if (e.slot == 0)
        {
            ++n;
            std::cout << "  [" << juce::String (e.ms - t0, 0) << " ms v14=" << e.v14 << " " << e.why << "]";
        }
    std::cout << "  => " << n << " message(s) to fader 1" << std::endl;
    p.releaseResources();
    return n;
}

// Knob in the synth window: the parameter changes by 0.005 every 10 ms (0.6 s). The motor must follow
// often and without long gaps (it used to step every 150-200 ms).
static bool knobTest()
{
    LinkHostProcessor p;
    p.isolatedForTest = true;
    p.followTrack = false;
    p.cc14 = true;
    p.setRateAndBufferSizeDetails (48000.0, 512);
    p.prepareToPlay (48000.0, 512);
    p.installInstrumentForTest (std::make_unique<FakeSynth>());
    p.bindRow (0, 0);
    juce::AudioBuffer<float> buf (2, 512);
    juce::MidiBuffer midi;
    auto* param = p.getInstrument()->getParameters()[0];
    for (int k = 0; k < 40; ++k) { p.processBlock (buf, midi); juce::MessageManager::getInstance()->runDispatchLoopUntil (10); }
    std::vector<LinkHostProcessor::MotorEvent> ev;
    p.drainMotorLog (ev);
    ev.clear();
    float v = param->getValue();
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    for (int k = 0; k < 60; ++k)
    {
        v = juce::jmin (1.0f, v + 0.005f);
        param->setValueNotifyingHost (v);   // like the synth GUI
        p.processBlock (buf, midi);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
    }
    for (int k = 0; k < 20; ++k) { p.processBlock (buf, midi); juce::MessageManager::getInstance()->runDispatchLoopUntil (10); }
    p.drainMotorLog (ev);
    int n = 0; double last = t0, maxGap = 0;
    for (auto& e : ev)
        if (e.slot == 0) { ++n; maxGap = juce::jmax (maxGap, e.ms - last); last = e.ms; }
    const float lastV = ev.empty() ? -1.0f : (float) ev.back().v14 / 16383.0f;
    std::cout << "  synth knob: " << n << " motor targets in 0.6 s, max gap " << juce::String (maxGap, 0) << " ms, last "
              << juce::String (lastV, 3) << " (knob " << juce::String (param->getValue(), 3) << ")" << std::endl;
    p.releaseResources();
    return n >= 30 && maxGap < 60.0 && std::abs (lastV - param->getValue()) < 0.01f;
}

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    // the Cubase port choice is kept in a test folder, not in the user's settings
    const auto settingsDir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("linkhost-test-settings");
    settingsDir.deleteRecursively();
    setenv ("LINKHOST_SETTINGS_DIR", settingsDir.getFullPathName().toRawUTF8(), 1);
    std::cout << "MidiShip Link Host test" << std::endl;

    if (std::getenv ("LINKHOST_SCAN") != nullptr)   // separate mode: VST3 scan (user cache)
    {
        juce::SharedResourcePointer<PluginScanner> sc;
        const auto t0 = juce::Time::getMillisecondCounter();
        sc->startVst3Scan();
        pump (600000, [&] { return ! sc->isScanning(); });
        int vst3 = 0;
        for (auto& t : sc->getInstruments())
            if (t.pluginFormatName == "VST3") { ++vst3; std::cout << "    VST3 instrument: " << t.manufacturerName << " / " << t.name << std::endl; }
        std::cout << "  scan " << (juce::Time::getMillisecondCounter() - t0) / 1000 << " s, VST3 instruments " << vst3
                  << ", blacklisted " << sc->numBlacklisted() << std::endl;
        return vst3 > 0 ? 0 : 1;
    }

    // ---- automation jump right after the device reported its fader (Logic: 0 -> max did not move the motor) ----
    {
        LinkHostProcessor p;
        p.isolatedForTest = true;
        p.followTrack = false;
        p.setRateAndBufferSizeDetails (48000.0, 512);
        p.prepareToPlay (48000.0, 512);
        juce::AudioBuffer<float> buf (2, 512);
        juce::MidiBuffer midi;
        auto run = [&] (int ms) { for (auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms; juce::Time::getMillisecondCounter() < end;)
                                  { p.processBlock (buf, midi); juce::MessageManager::getInstance()->runDispatchLoopUntil (10); } };
        p.values[0]->setValueNotifyingHost (0.0f);
        run (300);
        p.deviceFaderForTest (0, 0);   // the device reports its position
        run (30);
        std::vector<LinkHostProcessor::MotorEvent> ev;
        p.drainMotorLog (ev);
        ev.clear();
        p.values[0]->setValueNotifyingHost (1.0f);   // automation jump, within 300 ms of the report
        run (800);
        p.drainMotorLog (ev);
        bool sent = false;
        for (auto& e : ev) sent = sent || (e.slot == 0 && e.v14 > 16000);
        check (sent, "jump right after a fader report still reaches the motor (" + juce::String ((int) ev.size()) + " events)");
        p.releaseResources();
    }

    if (std::getenv ("LINKHOST_JUMP") != nullptr)
    {
        juce::ScopedJuceInitialiser_GUI g2;
        int worst = 0;
        for (bool c14 : { false, true })
            for (bool re : { false, true })
                worst = juce::jmax (worst, juce::jmax (jumpTest (c14, re), jumpTest (c14, re, 0.0f, 1.0f), jumpTest (c14, re, 1.0f, 0.0f)));
        std::cout << (worst == 1 ? "JUMP OK: one target per jump" : "JUMP: extra targets after a jump") << std::endl;
        const bool knob = knobTest();
        std::cout << (knob ? "KNOB OK: motor follows the synth knob smoothly" : "KNOB: motor lags/steps behind the synth knob") << std::endl;
        return worst == 1 && knob ? 0 : 1;
    }

    LinkHostProcessor proc;
    proc.setRateAndBufferSizeDetails (48000.0, 512);
    proc.prepareToPlay (48000.0, 512);

    juce::PluginDescription dls;
    bool found = false;
    const juce::String wanted = std::getenv ("LINKHOST_LOAD") != nullptr ? juce::String (std::getenv ("LINKHOST_LOAD")) : juce::String();
    for (auto& t : proc.scanner->getInstruments())
        if (wanted.isNotEmpty() ? (t.name == wanted && t.pluginFormatName == "VST3") : t.fileOrIdentifier.endsWith ("dls ,appl"))
            { dls = t; found = true; }
    if (wanted.isNotEmpty()) std::cout << "  instrument under test: " << dls.name << " " << dls.pluginFormatName << std::endl;
    check (found, "AU list contains Apple DLSMusicDevice (" + juce::String (proc.scanner->getInstruments().size()) + " AU/VST3 instruments)");
    if (! found) return 1;

    proc.loadInstrument (dls);
    pump (5000, [&] { return proc.hasInstrument(); });
    check (proc.hasInstrument(), "instrument loaded: " + proc.instrumentName() + " " + proc.loadError);
    if (! proc.hasInstrument()) return 1;

    if (wanted.isNotEmpty())
    {
        pump (4000);
        juce::MidiBuffer n0;
        n0.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110), 0);
        std::cout << "  first note before any parameter change, rms " << render (proc, n0, 40) << std::endl;
        juce::MidiBuffer off;
        off.addEvent (juce::MidiMessage::allNotesOff (1), 0);
        render (proc, off, 2);
    }
    auto& params = proc.getInstrument()->getParameters();
    std::cout << "  params: " << params.size() << std::endl;
    for (int i = 0; i < juce::jmin (8, params.size()); ++i)
        std::cout << "    " << i << ": " << params[i]->getName (64) << " = " << params[i]->getValue() << std::endl;
    check (params.size() > 0, "synth has parameters");
    if (params.isEmpty()) return 1;

    // row 1 (Fader 1) -> parameter 0
    const int k = 0;
    proc.bindRow (0, k);
    check (proc.rowResolved (0), "row 1 bound to " + proc.rowParamText (0));
    check (std::abs (proc.values[0]->get() - params[k]->getValue()) < 1.0e-4f, "Value 1 pulled from synth on bind");
    check (proc.rowForSlot (0) == 0, "fader 1 drives row 1");

    // Value 1 (host automation) -> synth parameter
    proc.values[0]->setValueNotifyingHost (0.25f);
    render (proc, {}, 1);
    check (std::abs (params[k]->getValue() - 0.25f) < 0.02f, "Value 1 = 0.25 -> synth param = " + juce::String (params[k]->getValue()));

    // synth parameter (knob in the synth window) -> Value 1
    pump (300);
    params[k]->setValueNotifyingHost (0.75f);
    pump (600, [&] { return std::abs (proc.values[0]->get() - 0.75f) < 0.02f; });
    check (std::abs (proc.values[0]->get() - 0.75f) < 0.02f, "synth param = 0.75 -> Value 1 = " + juce::String (proc.values[0]->get()));
    check (std::abs (proc.slotNorm (0) - proc.values[0]->get()) < 1.0e-6f, "fader 1 (motor) follows Value 1");

    // Learn param: row 2 binds to the knob moved in the synth
    proc.startParamLearn (1);
    pump (400);
    params[1]->setValueNotifyingHost (0.3f);
    pump (500, [&] { return proc.rowResolved (1); });
    check (proc.rowResolved (1) && proc.rowTargetIndex (1) == 1, "Learn param: row 2 -> " + proc.rowParamText (1));
    proc.values[1]->setValueNotifyingHost (0.75f);   // volume back
    render (proc, {}, 1);

    // sound: a note into the synth
    if (wanted.isNotEmpty()) pump (4000);   // big synths finish loading the patch in the background
    juce::MidiBuffer notes;
    notes.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110), 0);
    const float rms = render (proc, notes, 40);
    check (rms > 1.0e-4f, "note 60 renders audio, rms " + juce::String (rms, 5));

    // touch note 104 on the device channel does not reach the synth (the synth must not play it)
    {
        juce::MidiBuffer off;
        off.addEvent (juce::MidiMessage::allNotesOff (1), 0);
        off.addEvent (juce::MidiMessage::allSoundOff (1), 0);
        render (proc, off, 200);
        const float base = render (proc, {}, 20);   // synth reverb/delay tail
        juce::MidiBuffer touch;
        touch.addEvent (juce::MidiMessage::noteOn (1, 104, (juce::uint8) 127), 0);
        const float t = render (proc, touch, 20);
        check (t <= base * 1.2f + 1.0e-5f, "touch note 104 filtered, rms " + juce::String (t, 6) + " (tail " + juce::String (base, 6) + ")");
    }

    if (auto* shot = std::getenv ("LINKHOST_SNAPSHOT"))   // editor snapshot (README)
    {
        proc.bindRow (2, juce::jmin (2, params.size() - 1));
        proc.bindRow (kEncSlot, juce::jmin (3, params.size() - 1));
        std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
        pump (2500);
        const auto* sc = std::getenv ("LINKHOST_SNAPSHOT_SCALE");   // e.g. 1.25 = Windows 125 %
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, sc != nullptr ? (float) std::atof (sc) : 2.0f);
        juce::File f (juce::String::fromUTF8 (shot));
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (img, os);
        std::cout << "  snapshot " << f.getFullPathName() << std::endl;
    }

    // 5 controls: Fader 1…4 + Encoder, labels on screen
    {
        auto& ps = proc.getParameters();
        int ours = 0;
        for (auto* q : ps) if (dynamic_cast<juce::AudioParameterFloat*> (q) != nullptr) ++ours;
        check (kNumRows == 5 && proc.values[0]->getName (32) == "Fader 1" && proc.values[kEncSlot]->getName (32) == "Encoder",
               "host params: Fader 1..4 + Encoder (" + juce::String (ours) + ")");
        check (proc.slotParamName (0).isNotEmpty(), "fader 1 label = synth param name '" + proc.slotParamName (0) + "'");
        proc.startParamLearn (1);
        check (proc.learnRow.load() == 1, "param learn armed on fader 2");
        proc.cancelParamLearn();
    }
    // screen: encoder automation/synth do not switch the view to the encoder, a hand move does
    {
        proc.isolatedForTest = true;
        proc.ui.view = ShipUi::View::faders;
        bool flipped = false;
        for (int k = 0; k < 20; ++k)
        {
            proc.values[kEncSlot]->setValueNotifyingHost ((float) (k % 2) * 0.6f + 0.2f);
            proc.values[0]->setValueNotifyingHost ((float) k / 20.0f);
            pump (30);
            flipped |= proc.ui.view != ShipUi::View::faders;
        }
        check (! flipped, "encoder automation does not switch the screen to the encoder");
        proc.uiBeginGesture (kEncSlot);
        proc.uiSetValue (kEncSlot, 0.5f);
        proc.uiEndGesture (kEncSlot);
        pump (50);
        check (proc.ui.view == ShipUi::View::encoder, "turning the encoder shows the encoder screen");
        proc.uiBeginGesture (0);
        proc.uiSetValue (0, 0.3f);
        proc.uiEndGesture (0);
        pump (50);
        check (proc.ui.view == ShipUi::View::faders, "moving a fader shows the faders screen");
        proc.values[0]->setValueNotifyingHost (0.75f);   // as before: saving is checked next
        pump (300);
        proc.isolatedForTest = false;
    }
    // an old state with 8 rows does not crash the plug-in: the extra rows are ignored
    {
        juce::XmlElement x ("MidiShipLinkHost");
        x.setAttribute ("version", 1);
        auto* pe = x.createNewChildElement ("Preset");
        pe->setAttribute ("index", 0);
        for (int r = 0; r < 8; ++r)
        {
            auto* rr = pe->createNewChildElement ("Row");
            rr->setAttribute ("index", r); rr->setAttribute ("src", 7 - r); rr->setAttribute ("param", r); rr->setAttribute ("name", "P" + juce::String (r));
            auto* v = x.createNewChildElement ("Value");
            v->setAttribute ("index", r); v->setAttribute ("v", 0.5);
        }
        juce::MemoryBlock mb;
        juce::AudioProcessor::copyXmlToBinary (x, mb);
        LinkHostProcessor p3;
        p3.setStateInformation (mb.getData(), (int) mb.getSize());
        pump (200);
        check (p3.row (4).source == 4 && p3.row (4).paramName == "P4", "old 8-row state loads (rows 0..4, fixed sources)");
    }

    // our editor opened/closed many times (Logic recreates it on track change): synth window follows, no crash
    for (int k = 0; k < 6; ++k)
    {
        std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
        pump (k % 2 == 0 ? 50 : 0);
    }
    pump (100);
    check (true, "editor open/close x6 with the synth window");

    // save and restore
    juce::MemoryBlock state;
    proc.getStateInformation (state);
    check (state.getSize() > 100, "state size " + juce::String ((int) state.getSize()));
    {
        LinkHostProcessor p2;
        p2.setRateAndBufferSizeDetails (48000.0, 512);
        p2.prepareToPlay (48000.0, 512);
        p2.setStateInformation (state.getData(), (int) state.getSize());
        pump (5000, [&] { return p2.hasInstrument(); });
        pump (500);   // AU applies the state asynchronously: Value catches up via polling (up to ~0.35 s)
        check (p2.hasInstrument() && p2.instrumentName() == proc.instrumentName(), "restored instrument " + p2.instrumentName());
        check (p2.rowResolved (0) && p2.rowTargetIndex (0) == proc.rowTargetIndex (0), "restored row 1 -> " + p2.rowParamText (0));
        if (p2.hasInstrument())
            check (std::abs (p2.getInstrument()->getParameters()[k]->getValue() - 0.75f) < 0.02f, "restored synth state (param = "
                   + juce::String (p2.getInstrument()->getParameters()[k]->getValue()) + ")");
        check (std::abs (p2.values[0]->get() - 0.75f) < 0.02f, "restored Value 1 = " + juce::String (p2.values[0]->get()));
        p2.releaseResources();
    }

    // preset 2: its own binding
    proc.currentPreset = 1;
    proc.applyPreset();
    check (! proc.rowResolved (0), "preset 2 has its own (empty) mapping");
    proc.currentPreset = 0;
    proc.applyPreset();
    check (proc.rowResolved (0), "preset 1 mapping back");

    proc.unloadInstrument();
    check (! proc.hasInstrument(), "unloaded");

    // ---- instrument source B: "DAW instrument" (stub REAPER track: Link Host + ReaSynth) ----
    {
        using namespace stubreaper;
        fx = { { "VST3i: MidiShip Link Host (MidiShip)", "{SELF}", { "Fader 1" }, { 0.0 } },
               { "VSTi: ReaSynth (Cockos)", "{SYNTH}", { "Volume", "Attack", "Cutoff" }, { 0.5, 0.1, 0.3 } } };
        proc.dawApiForTest = api();
        proc.useDawInstrument();
        check (proc.isDawInstrument() && proc.getInstrument() != nullptr
               && proc.getInstrument()->getParameters().size() == 3, "DAW instrument: 3 track parameters, Link Host itself skipped");
        const auto names = proc.instrumentParamNames();
        check (names[2] == "ReaSynth: Cutoff", "DAW instrument: names \"FX: parameter\" (" + names[2] + ")");
        proc.bindRow (0, 2);   // Fader 1 -> ReaSynth Cutoff
        check (proc.rowResolved (0), "DAW instrument: Fader 1 bound to Cutoff");
        // fader -> DAW
        proc.uiBeginGesture (0); proc.uiSetValue (0, 0.8f); proc.uiEndGesture (0);
        pump (300);
        check (std::abs (fx[1].pv[2] - 0.8) < 1.0e-3, "DAW instrument: fader writes the track FX parameter (" + juce::String (fx[1].pv[2]) + ")");
        // DAW knob -> Value 1 (motor)
        fx[1].pv[2] = 0.25;
        pump (400);
        check (std::abs (proc.slotNorm (0) - 0.25f) < 1.0e-3f, "DAW instrument: knob in the DAW moves fader 1 (" + juce::String (proc.slotNorm (0)) + ")");
        // FX moved: a new FX in front of ReaSynth, the binding follows the GUID
        fx.insert (fx.begin() + 1, { "JS: Gain", "{GAIN}", { "Gain" }, { 0.5 } });
        pump (600);
        check (proc.rowResolved (0) && proc.getInstrument()->getParameters().size() == 4
               && proc.slotParamName (0) == "ReaSynth: Cutoff", "DAW instrument: binding survives reordering FX (" + proc.slotParamName (0) + ")");
        fx[2].pv[2] = 0.6;
        pump (400);
        check (std::abs (proc.slotNorm (0) - 0.6f) < 1.0e-3f, "DAW instrument: feedback after reordering");
        // Learn: touch Attack in the DAW
        proc.startParamLearn (1);
        pump (700);
        fx[2].pv[1] = 0.7; lastT = 1; lastF = 2; lastP = 1;
        pump (600);
        check (proc.slotParamName (1) == "ReaSynth: Attack", "DAW instrument: Learn by touching a DAW knob (" + proc.slotParamName (1) + ")");
        // saved and restored
        juce::MemoryBlock st;
        proc.getStateInformation (st);
        proc.unloadInstrument();
        check (! proc.isDawInstrument(), "DAW instrument: back to hosted plug-in");
        proc.setStateInformation (st.getData(), (int) st.getSize());
        pump (300);
        check (proc.isDawInstrument() && proc.slotParamName (0) == "ReaSynth: Cutoff", "DAW instrument: restored from the saved state");
        proc.unloadInstrument();
        proc.dawApiForTest.reset();
    }

    // ---- DAW instrument in Cubase: Quick Controls 1..5 of the selected track (MIDI Remote script) ----
    {
        proc.cubaseForTest = true;
        proc.useDawInstrument();
        check (proc.isDawInstrument() && proc.quickControls.load() && proc.slotParamName (0) == "Quick Control 1"
               && proc.slotParamName (kEncSlot) == "Quick Control 5", "Cubase: faders 1-4 / encoder = Quick Controls 1-5");
        // the script reports the host value of Quick Control 2 -> fader 2
        proc.port->feedbackValue[1] = 12000;
        proc.port->feedbackSeq[1].fetch_add (1);
        pump (300);
        check (std::abs (proc.slotNorm (1) - 12000.0f / 16383.0f) < 1.0e-3f, "Cubase: Quick Control value from the host moves fader 2");
        proc.unloadInstrument();
        proc.cubaseForTest = false;
    }

    // ---- the host stops calling processBlock (REAPER: idle track): selecting the track still moves the motors ----
    {
        LinkHostProcessor a, b;
        for (auto* x : { &a, &b })
        {
            x->isolatedForTest = true;
            x->setRateAndBufferSizeDetails (48000.0, 512);
            x->prepareToPlay (48000.0, 512);
        }
        a.values[0]->setValueNotifyingHost (0.2f);
        b.values[0]->setValueNotifyingHost (0.7f);
        a.port->claimOwner (&a);
        pump (400);
        std::vector<LinkHostProcessor::MotorEvent> ev;
        b.drainMotorLog (ev);
        ev.clear();
        b.port->claimOwner (&b);   // like REAPER: the other track got selected, no processBlock calls
        pump (400);
        b.drainMotorLog (ev);
        bool moved = false;
        for (auto& e : ev) moved = moved || (e.slot == 0 && std::abs (e.v14 - juce::roundToInt (0.7f * 16383)) < 200);
        check (moved, "idle track: becoming the selected one sends its fader values (" + juce::String ((int) ev.size()) + " events)");
        a.releaseResources(); b.releaseResources();
        proc.port->claimOwner (&proc);
    }

    // ---- the hand moved the device faders (touch + CC + release go to every instance), then another track is
    //      selected: its values must reach the motors (Windows: they did not, until a fader was moved in the window) ----
    {
        LinkHostProcessor a, b;
        for (auto* x : { &a, &b })
        {
            x->isolatedForTest = true;
            x->setRateAndBufferSizeDetails (48000.0, 512);
            x->prepareToPlay (48000.0, 512);
        }
        a.values[0]->setValueNotifyingHost (0.2f);
        b.values[0]->setValueNotifyingHost (0.7f);
        a.port->claimOwner (&a);
        pump (400);
        const uint8_t ch = (uint8_t) a.deviceChannelForTest();
        for (auto* x : { &a, &b }) x->deviceMidiForTest ((uint8_t) (0x90 | ch), 0x68, 127);   // touch fader 1
        for (int v = 30; v <= 60; v += 10)
        {
            for (auto* x : { &a, &b }) x->deviceMidiForTest ((uint8_t) (0xB0 | ch), (uint8_t) a.deviceCcForTest (0), (uint8_t) v);
            pump (30);
        }
        for (auto* x : { &a, &b }) x->deviceMidiForTest ((uint8_t) (0x90 | ch), 0x68, 0);   // release
        pump (600);
        std::vector<LinkHostProcessor::MotorEvent> ev;
        b.drainMotorLog (ev);
        ev.clear();
        b.port->claimOwner (&b);   // another track selected
        pump (500);
        b.drainMotorLog (ev);
        bool moved = false;
        for (auto& e : ev) moved = moved || (e.slot == 0 && std::abs (e.v14 - juce::roundToInt (0.7f * 16383)) < 200);
        check (moved, "after moving the device faders, selecting another track moves the motors (" + juce::String ((int) ev.size()) + " events)");
        ev.clear();
        a.drainMotorLog (ev);
        ev.clear();
        a.port->claimOwner (&a);   // and back
        pump (500);
        a.drainMotorLog (ev);
        bool back = false;
        for (auto& e : ev) back = back || (e.slot == 0 && std::abs (e.v14 - juce::roundToInt (60 / 127.0f * 16383)) < 300);
        check (back, "and back to the first track (" + juce::String ((int) ev.size()) + " events)");
        a.releaseResources(); b.releaseResources();
        proc.port->claimOwner (&proc);
    }

    // ---- Cubase through the device's Host port (firmware relay), with a stub device + stub firmware ----
    {
        bool realDevice = false;
        for (auto& d : juce::MidiOutput::getAvailableDevices()) realDevice = realDevice || d.name.startsWithIgnoreCase ("MidiShip-M");
        if (realDevice)
            std::cout << "  (skip: a real MidiShip-M is connected — the Host port test needs a stub device)" << std::endl;
        else
        {
            struct FirmwareStub : juce::MidiInputCallback
            {
                std::unique_ptr<juce::MidiOutput> out;   // "MidiShip-M" source: device -> computer, main port
                std::atomic<int> queries { 0 }, pitchBends { 0 };
                void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m) override
                {
                    if (! m.isSysEx() || m.getSysExDataSize() < 5) return;
                    const auto* d = m.getSysExData();
                    if (d[0] != 0x7D || d[1] != 0x4D || d[2] != 0x53) return;
                    if (d[3] == 0x61 && m.getSysExDataSize() >= 8 && d[4] == 0x7D && d[7] == 0x49)
                    {
                        ++queries;   // the script (on the Host port) answers; the firmware relays it to the main port
                        const uint8_t beacon[] = { 0x7D, 0x4D, 0x53, 0x48, 0x01 };
                        out->sendMessageNow (juce::MidiMessage::createSysExMessage (beacon, (int) sizeof (beacon)));
                    }
                    if (d[3] == 0x60 && d[4] == 0x0E) ++pitchBends;   // Quick Control -> pitch bend on the Host port
                }
            } fw;
            fw.out = juce::MidiOutput::createNewDevice ("MidiShip-M");
            auto fwIn   = juce::MidiInput::createNewDevice ("MidiShip-M", &fw);
            auto hostIn = juce::MidiOutput::createNewDevice ("MidiShip-M Host");   // only its name matters here
            check (fw.out != nullptr && fwIn != nullptr && hostIn != nullptr, "stub device with Host port created");
            if (fw.out != nullptr && fwIn != nullptr && hostIn != nullptr)
            {
                fwIn->start();
                pump (300);
                proc.port->rescanNow();
                proc.port->rescanHostPort (true);
                for (int t = 0; t < 12 && ! proc.port->surfaceHandshake(); ++t) pump (250);
                check (proc.port->hostViaDevice() && proc.port->getHostPortName() == "MidiShip-M Host",
                       "Cubase via the device's Host port (" + proc.port->getHostPortName() + ")");
                check (fw.queries.load() > 0 && proc.port->surfaceHandshake(), "query through the device, script answered");
                const uint8_t sel[] = { 0x7D, 0x4D, 0x53, 0x50, 'H', 'o', 's', 't', 'T', 'r', 'k' };
                fw.out->sendMessageNow (juce::MidiMessage::createSysExMessage (sel, (int) sizeof (sel)));
                pump (300);
                check (proc.port->getSelectedStripName() == "HostTrk", "selected track through the device (" + proc.port->getSelectedStripName() + ")");
                proc.port->sendQuickControl (0, 8192);
                pump (300);
                check (fw.pitchBends.load() > 0, "Quick Control goes to the Host port through the device");
                fwIn->stop();
            }
            fwIn.reset(); fw.out.reset(); hostIn.reset();
            pump (300);
            proc.port->rescanNow();
            proc.port->rescanHostPort (true);
        }
    }

    // ---- Cubase script port with any name: the plug-in asks, the script (stub) answers with its beacon ----
    // (older firmware; a connected MidiShip-M with the Host port is used instead, so then this is skipped)
    if (proc.port->hostViaDevice())
        std::cout << "  (skip: the connected MidiShip-M has the Host port — virtual-port test not applicable)" << std::endl;
    else
    {
        struct ScriptStub : juce::MidiInputCallback
        {
            std::unique_ptr<juce::MidiOutput> out;
            std::atomic<int> queries { 0 };
            void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m) override
            {
                const auto* d = m.getSysExData();
                if (m.isSysEx() && m.getSysExDataSize() >= 4 && d[0] == 0x7D && d[1] == 0x4D && d[2] == 0x53 && d[3] == 0x49)
                {
                    ++queries;
                    const uint8_t beacon[] = { 0x7D, 0x4D, 0x53, 0x48, 0x01 };
                    if (out) out->sendMessageNow (juce::MidiMessage::createSysExMessage (beacon, (int) sizeof (beacon)));
                }
            }
        } stub;
        stub.out = juce::MidiOutput::createNewDevice ("LinkHostTest virtual");
        auto stubIn = juce::MidiInput::createNewDevice ("LinkHostTest virtual", &stub);
        check (stub.out != nullptr && stubIn != nullptr, "test virtual port created");
        if (stub.out != nullptr && stubIn != nullptr)
        {
            stubIn->start();
            pump (300);
            proc.port->rescanHostPort (true);   // like Rescan: query goes out, the stub answers
            for (int t = 0; t < 16 && proc.port->getHostPortName() != "LinkHostTest virtual"; ++t) pump (250);
            check (stub.queries.load() > 0, "query reached the script port (" + juce::String (stub.queries.load()) + ")");
            check (proc.port->getHostPortName() == "LinkHostTest virtual" && proc.port->surfaceHandshake(),
                   "Cubase link port found by the answer (" + proc.port->getHostPortName() + ")");
            check (settingsDir.getChildFile ("cubase-port.xml").loadFileAsString().contains ("LinkHostTest virtual"),
                   "Cubase link port remembered");
            stubIn->stop();
        }
    }

    proc.releaseResources();

    // the built VST3 and AU load as instruments
    for (auto* fmt : proc.scanner->formatManager.getFormats())
    {
        juce::OwnedArray<juce::PluginDescription> found;
        const auto id = fmt->getName() == "VST3"
            ? juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Audio/Plug-Ins/VST3/MidiShip Link Host.vst3").getFullPathName()
            : juce::String ("AudioUnit:Synths/aumu,Mshh,Mshp");
        if (fmt->getName() != "VST3" && fmt->getName() != "AudioUnit") continue;
        fmt->findAllTypesForFile (found, id);
        int outs = -1;
        juce::String err;
        if (! found.isEmpty())
            if (auto inst = proc.scanner->formatManager.createPluginInstance (*found[0], 48000.0, 512, err))
                outs = inst->getTotalNumOutputChannels();
        check (found.size() == 1 && found[0]->isInstrument && outs == 2,
               fmt->getName() + ": " + (found.isEmpty() ? juce::String ("not found") : found[0]->name + ", instrument, instance outputs " + juce::String (outs) + " " + err));
    }

    std::cout << (failures == 0 ? "ALL PASSED" : juce::String (failures) + " FAILED") << std::endl;
    return failures == 0 ? 0 : 1;
}
