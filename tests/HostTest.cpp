// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// Автотест MidiShip Link Host без DAW: процессор + Apple DLSMusicDevice (есть на любом Mac).
// Проверяет: загрузку синта, привязку строки, Value -> синт, синт -> Value, звук, сохранение/восстановление.
#include "../Source/PluginProcessor.h"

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
// Синт-заглушка для теста «прыжка»: параметр квантуется (шаг 1/100, как у многих синтов),
// о своём значении синт сообщает асинхронно (как AU-событие).
struct FakeParam : juce::HostedAudioProcessorParameter
{
    std::atomic<float> v { 0.5f };
    juce::String getParameterID() const override  { return "cutoff"; }
    float getValue() const override                { return v.load(); }
    void setValue (float nv) override
    {
        const float q = std::round (nv * 100.0f) / 100.0f;   // квантование синта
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

// Прыжок по таймлайну: Value 1 скачком 0.20 -> 0.8137, дальше 1,5 с «реального» времени (блок 10,7 мс + таймер).
// reassert: хост в Read заново выставляет значение автоматизации каждый блок.
static int jumpTest (bool cc14, bool reassert)
{
    LinkHostProcessor p;
    p.isolatedForTest = true;       // реальный MidiShip-M (если подключён) не участвует
    p.followTrack = false;          // этот экземпляр всегда ведёт прибор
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
    p.values[0]->setValueNotifyingHost (0.2f);
    run (800, reassert ? 0.2f : -1.0f);
    std::vector<LinkHostProcessor::MotorEvent> ev;
    p.drainMotorLog (ev);
    ev.clear();

    const double t0 = juce::Time::getMillisecondCounterHiRes();
    p.values[0]->setValueNotifyingHost (0.8137f);   // прыжок
    run (1500, reassert ? 0.8137f : -1.0f);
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

// Ручка в окне синта: параметр меняется каждые 10 мс на 0.005 (0,6 с). Мотор должен идти следом
// часто и без больших пауз (раньше — рывки раз в 150–200 мс).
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
        param->setValueNotifyingHost (v);   // как GUI синта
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
    std::cout << "MidiShip Link Host test" << std::endl;

    if (std::getenv ("LINKHOST_SCAN") != nullptr)   // отдельный режим: сканирование VST3 (кеш пользователя)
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

    if (std::getenv ("LINKHOST_JUMP") != nullptr)
    {
        juce::ScopedJuceInitialiser_GUI g2;
        int worst = 0;
        for (bool c14 : { false, true })
            for (bool re : { false, true })
                worst = juce::jmax (worst, jumpTest (c14, re));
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

    // строка 1 (Fader 1) -> параметр 0
    const int k = 0;
    proc.bindRow (0, k);
    check (proc.rowResolved (0), "row 1 bound to " + proc.rowParamText (0));
    check (std::abs (proc.values[0]->get() - params[k]->getValue()) < 1.0e-4f, "Value 1 pulled from synth on bind");
    check (proc.rowForSlot (0) == 0, "fader 1 drives row 1");

    // Value 1 (автоматизация хоста) -> параметр синта
    proc.values[0]->setValueNotifyingHost (0.25f);
    render (proc, {}, 1);
    check (std::abs (params[k]->getValue() - 0.25f) < 0.02f, "Value 1 = 0.25 -> synth param = " + juce::String (params[k]->getValue()));

    // параметр синта (ручка в окне синта) -> Value 1
    pump (300);
    params[k]->setValueNotifyingHost (0.75f);
    pump (600, [&] { return std::abs (proc.values[0]->get() - 0.75f) < 0.02f; });
    check (std::abs (proc.values[0]->get() - 0.75f) < 0.02f, "synth param = 0.75 -> Value 1 = " + juce::String (proc.values[0]->get()));
    check (std::abs (proc.slotNorm (0) - proc.values[0]->get()) < 1.0e-6f, "fader 1 (motor) follows Value 1");

    // Learn param: строка 2 привязывается к ручке, которую пошевелили в синте
    proc.startParamLearn (1);
    pump (400);
    params[1]->setValueNotifyingHost (0.3f);
    pump (500, [&] { return proc.rowResolved (1); });
    check (proc.rowResolved (1) && proc.rowTargetIndex (1) == 1, "Learn param: row 2 -> " + proc.rowParamText (1));
    proc.values[1]->setValueNotifyingHost (0.75f);   // громкость обратно
    render (proc, {}, 1);

    // звук: нота в синт
    if (wanted.isNotEmpty()) pump (4000);   // большие синты догружают патч в фоне
    juce::MidiBuffer notes;
    notes.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 110), 0);
    const float rms = render (proc, notes, 40);
    check (rms > 1.0e-4f, "note 60 renders audio, rms " + juce::String (rms, 5));

    // нота касания 104 на канале прибора в синт не попадает (синт не должен её сыграть)
    {
        juce::MidiBuffer off;
        off.addEvent (juce::MidiMessage::allNotesOff (1), 0);
        off.addEvent (juce::MidiMessage::allSoundOff (1), 0);
        render (proc, off, 200);
        const float base = render (proc, {}, 20);   // хвост реверба/дилея синта
        juce::MidiBuffer touch;
        touch.addEvent (juce::MidiMessage::noteOn (1, 104, (juce::uint8) 127), 0);
        const float t = render (proc, touch, 20);
        check (t <= base * 1.2f + 1.0e-5f, "touch note 104 filtered, rms " + juce::String (t, 6) + " (tail " + juce::String (base, 6) + ")");
    }

    if (auto* shot = std::getenv ("LINKHOST_SNAPSHOT"))   // снимок редактора (README)
    {
        proc.bindRow (2, juce::jmin (2, params.size() - 1));
        proc.bindRow (kEncSlot, juce::jmin (3, params.size() - 1));
        std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
        pump (2500);
        auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
        juce::File f (juce::String::fromUTF8 (shot));
        f.deleteFile();
        juce::FileOutputStream os (f);
        juce::PNGImageFormat().writeImageToStream (img, os);
        std::cout << "  snapshot " << f.getFullPathName() << std::endl;
    }

    // 5 элементов: Fader 1…4 + Encoder, подписи на экране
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
    // экран: автоматизация/синт энкодера не переключают вид на энкодер, движение рукой — переключает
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
        proc.values[0]->setValueNotifyingHost (0.75f);   // как было: дальше проверяется сохранение
        pump (300);
        proc.isolatedForTest = false;
    }
    // старый state с 8 строками (Value 1…8) не роняет плагин: лишнее игнорируется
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

    // сохранение и восстановление
    juce::MemoryBlock state;
    proc.getStateInformation (state);
    check (state.getSize() > 100, "state size " + juce::String ((int) state.getSize()));
    {
        LinkHostProcessor p2;
        p2.setRateAndBufferSizeDetails (48000.0, 512);
        p2.prepareToPlay (48000.0, 512);
        p2.setStateInformation (state.getData(), (int) state.getSize());
        pump (5000, [&] { return p2.hasInstrument(); });
        pump (500);   // AU применяет state асинхронно: Value подтягивается опросом (до ~0,35 с)
        check (p2.hasInstrument() && p2.instrumentName() == proc.instrumentName(), "restored instrument " + p2.instrumentName());
        check (p2.rowResolved (0) && p2.rowTargetIndex (0) == proc.rowTargetIndex (0), "restored row 1 -> " + p2.rowParamText (0));
        if (p2.hasInstrument())
            check (std::abs (p2.getInstrument()->getParameters()[k]->getValue() - 0.75f) < 0.02f, "restored synth state (param = "
                   + juce::String (p2.getInstrument()->getParameters()[k]->getValue()) + ")");
        check (std::abs (p2.values[0]->get() - 0.75f) < 0.02f, "restored Value 1 = " + juce::String (p2.values[0]->get()));
        p2.releaseResources();
    }

    // пресет 2: своя привязка
    proc.currentPreset = 1;
    proc.applyPreset();
    check (! proc.rowResolved (0), "preset 2 has its own (empty) mapping");
    proc.currentPreset = 0;
    proc.applyPreset();
    check (proc.rowResolved (0), "preset 1 mapping back");

    proc.unloadInstrument();
    check (! proc.hasInstrument(), "unloaded");
    proc.releaseResources();

    // собранный VST3 и AU грузятся как инструменты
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
