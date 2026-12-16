// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PluginProcessor.h"
#include "DawInstrument.h"
#include "PluginEditor.h"

//==============================================================================
// Hosted synth window (separate DocumentWindow, owned by the processor, message thread only)
class SynthWindow : public juce::DocumentWindow
{
public:
    SynthWindow (juce::AudioProcessorEditor* editor, const juce::String& title, std::function<void()> onClose)
        : DocumentWindow (title, juce::Colour (0xff1b1b1d), DocumentWindow::closeButton | DocumentWindow::minimiseButton),
          closed (std::move (onClose))
    {
        setUsingNativeTitleBar (true);
        setContentOwned (editor, true);
        setResizable (editor->isResizable(), false);
        setAlwaysOnTop (true);   // plug-in windows float above the DAW; otherwise the synth hides behind the host window
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
        toFront (true);
    }
    void closeButtonPressed() override { if (closed) juce::MessageManager::callAsync (closed); }
    void moved() override { DocumentWindow::moved(); if (onMoved) onMoved (getPosition()); }
    std::function<void (juce::Point<int>)> onMoved;

private:
    std::function<void()> closed;
};

//==============================================================================
static juce::AudioParameterFloat* makeValueParam (int row)
{
    const bool enc = row == kEncSlot;
    return new juce::AudioParameterFloat (juce::ParameterID { enc ? juce::String ("encoder") : "fader" + juce::String (row + 1), 1 },
                                          enc ? juce::String ("Encoder") : "Fader " + juce::String (row + 1),
                                          juce::NormalisableRange<float> (0.0f, 1.0f), 0.0f,
                                          juce::AudioParameterFloatAttributes()
                                              .withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v * 127.0f)); })
                                              .withValueFromStringFunction ([] (const juce::String& s) { return juce::jlimit (0.0f, 1.0f, s.getFloatValue() / 127.0f); }));
}

static int64_t msNow() { return (int64_t) juce::Time::getMillisecondCounter(); }

// Debug log: compiled in only with MIDISHIP_HOST_DEBUG=1 (Debug builds or -DMIDISHIP_HOST_DEBUG=ON);
// release builds never write a log. In a debug build it is written only if /tmp/midiship-link-host-debug exists.
#ifndef MIDISHIP_HOST_DEBUG
 #define MIDISHIP_HOST_DEBUG 0
#endif

#if MIDISHIP_HOST_DEBUG
static juce::File debugDir()   // /tmp on macOS, %TEMP% on Windows
{
   #if JUCE_MAC
    return juce::File ("/tmp");
   #else
    return juce::File::getSpecialLocation (juce::File::tempDirectory);
   #endif
}
#endif

bool LinkHostProcessor::debugEnabled()
{
   #if MIDISHIP_HOST_DEBUG
    static const bool on = debugDir().getChildFile ("midiship-link-host-debug").exists();
    return on;
   #else
    return false;
   #endif
}

void LinkHostProcessor::debugText ([[maybe_unused]] const juce::String& s)
{
   #if MIDISHIP_HOST_DEBUG
    if (! debugEnabled()) return;
    juce::File f (debugDir().getChildFile ("midiship-link-host.log"));
    if (f.getSize() > 8 * 1024 * 1024) f.deleteFile();
    f.appendText (juce::String (juce::Time::getMillisecondCounterHiRes(), 1) + "  #" + juce::String (instanceId) + " " + s + "\n");
   #endif
}

juce::String LinkHostProcessor::normName (const juce::String& s)
{
    juce::String r;
    for (auto ch : s) if (ch < 128 && juce::CharacterFunctions::isLetterOrDigit (ch)) r += juce::CharacterFunctions::toLowerCase (ch);
    return r;
}

bool LinkHostProcessor::stripNameMatches (const juce::String& strip, const juce::String& track)
{
    const auto a = normName (strip), b = normName (track);
    if (a.isEmpty() || b.isEmpty()) return false;
    if (a == b || b.startsWith (a)) return true;
    if (a.length() < 3 || a[0] != b[0]) return false;
    int j = 0;
    for (int i = 0; i < b.length() && j < a.length(); ++i) if (b[i] == a[j]) ++j;
    return j == a.length();
}

// Message thread: a track was selected (Mackie surface / Cubase script) -> its instance drives MidiShip-M
void LinkHostProcessor::followLogicSelection()
{
    if (! followTrack.load() || ! followSurface.load()) return;
    port->enableSurface();

    const bool owner = port->isOwnerStrict (this);
    if (owner && ! wasOwnerMsg)
    {
        const auto sel = port->getSelectedStripName();
        bool named = false;
        for (auto& n : port->getTrackNames()) named = named || stripNameMatches (sel, n);
        if (sel.isNotEmpty() && sel != surfaceAlias && ! named)
        {
            surfaceAlias = sel;
            port->setAlias (sel, this);
            debugText ("SURF learned \"" + sel + "\" for track \"" + trackName + "\"");
        }
    }
    wasOwnerMsg = owner;

    const auto seq = port->getSurfaceSeq();
    if (seq == seenSurfaceSeq) return;
    seenSurfaceSeq = seq;
    const auto strip = port->getSelectedStripName();
    bool match = false;
    // 1) exact track name (Cubase sends the full name). Several tracks with the same name: the track
    //    colour decides; if it can't, keep the current owner (no flip-flopping between instances).
    std::vector<std::pair<uintptr_t, int>> exact;
    for (auto& [who, name, rgb] : port->getTracks())
        if (strip.isNotEmpty() && normName (name) == normName (strip)) exact.emplace_back (who, rgb);
    if (exact.size() == 1)
        match = exact[0].first == (uintptr_t) this;
    else if (exact.size() > 1)
    {
        const int sel = port->getSelectedColour();
        auto dist = [sel] (int c)
        {
            if (sel < 0 || c < 0) return 1 << 30;
            int d = 0;
            for (int sh : { 16, 8, 0 }) d += std::abs (((sel >> sh) & 0xFF) - ((c >> sh) & 0xFF));
            return d;
        };
        uintptr_t best = 0; int bestD = 1 << 30; bool tie = false;
        for (auto& [who, rgb] : exact)
        {
            const int d = dist (rgb);
            if (d < bestD) { bestD = d; best = who; tie = false; }
            else if (d == bestD) tie = true;
        }
        match = ! tie && bestD < 48 && best == (uintptr_t) this;
    }
    else if (! port->isFullNameSelection())   // Cubase: a track without Link Host — keep the current owner
    {
        // 2) Logic's Mackie strip names are shortened: prefix / abbreviation match, else a learned alias
        bool anyNameMatches = false;
        for (auto& n : port->getTrackNames()) anyNameMatches = anyNameMatches || stripNameMatches (strip, n);
        match = strip.isNotEmpty()
             && (anyNameMatches ? stripNameMatches (strip, trackName)
                                : port->aliasOwner (strip) == (uintptr_t) this);
    }
    if (match) port->claimOwner (this);
    debugText ("SURF selected \"" + strip + "\" colour " + juce::String::toHexString (port->getSelectedColour())
               + " track \"" + trackName + "\" exact " + juce::String ((int) exact.size()) + " " + (match ? "MATCH" : "no match"));
}

//==============================================================================
LinkHostProcessor::LinkHostProcessor()
    : AudioProcessor (kMidiFxBuild ? BusesProperties()
                                   : BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    static std::atomic<int> nextId { 1 };
    instanceId = nextId.fetch_add (1);

    // AU (Logic): the port and virtual surface live until the process ends. Otherwise, when a project was
    // closed/opened or the plug-in recreated, the surface vanished and reappeared and Logic added
    // another Mackie Control in Control Surfaces Setup each time. Logic never unloads the AU bundle, so this is safe;
    // a host may unload the VST3 module: there the shared port lives while instances exist.
    if (wrapperType == wrapperType_AudioUnit)
    {
        static auto* keepAlive = new juce::SharedResourcePointer<MidiShipPort>();
        juce::ignoreUnused (keepAlive);
    }

    for (int r = 0; r < kNumRows; ++r)
    {
        values[r] = makeValueParam (r);
        addParameter (values[r]);
        targetIndex[r] = -1;
        pushedValue[r] = -1.0f;
        synthEcho[r] = -1.0f;
    }
    for (int i = 0; i < kNumSlots; ++i)
    {
        lastSent14[i] = -1;
        echoValue14[i] = -1;
        activeCC[i] = 0;
        slotRow[i] = -1;
    }
    for (auto& c : devCC) c = -1;
    applyPreset (true);

    port->addListener (this);
    startTimerHz (100);
}

LinkHostProcessor::~LinkHostProcessor()
{
    stopTimer();
    *alive = false;
    closeSynthWindow();
    port->removeListener (this);
    port->releaseOwner (this);
    port->setAlias ({}, this);
    port->setTrackName (this, {});

    std::unique_ptr<juce::AudioPluginInstance> old;
    {
        const juce::ScopedLock sl (stateLock);
        const juce::SpinLock::ScopedLockType il (innerLock);
        old = std::move (inner);
        for (auto& t : target) t = nullptr;
    }
    if (old != nullptr) old->removeListener (this);
}

void LinkHostProcessor::prepareToPlay (double sr, int block)
{
    sampleRate = sr;
    preparedRate = sr;
    preparedBlock = juce::jmax (block, 32);
    prepared = true;
    scratch.ensureSize (4096);
    chunkMidi.ensureSize (4096);
    for (auto& v : lastSent14) v = -1;

    const juce::ScopedLock sl (stateLock);
    if (inner != nullptr)
    {
        juce::AudioBuffer<float> nb (juce::jmax (2, inner->getTotalNumInputChannels(), inner->getTotalNumOutputChannels()), preparedBlock);
        inner->setRateAndBufferSizeDetails (sr, preparedBlock);
        inner->prepareToPlay (sr, preparedBlock);
        const juce::SpinLock::ScopedLockType il (innerLock);
        std::swap (innerBuffer, nb);
    }
}

void LinkHostProcessor::releaseResources()
{
    prepared = false;
    const juce::ScopedLock sl (stateLock);
    if (inner != nullptr) inner->releaseResources();
}

void LinkHostProcessor::setNonRealtime (bool isNonRealtime) noexcept
{
    AudioProcessor::setNonRealtime (isNonRealtime);
    const juce::SpinLock::ScopedLockType il (innerLock);
    if (inner != nullptr) inner->setNonRealtime (isNonRealtime);
}

//==============================================================================
// Hosted instrument
juce::String LinkHostProcessor::instrumentName() const
{
    if (inner != nullptr) return inner->getName();
    if (pendingInnerXml != nullptr)
        if (auto* d = pendingInnerXml->getChildByName ("PLUGIN"))
            return d->getStringAttribute ("name");
    return {};
}

void LinkHostProcessor::loadInstrument (const juce::PluginDescription& desc, const juce::MemoryBlock* state,
                                        bool showWindowWhenLoaded)
{
    JUCE_ASSERT_MESSAGE_THREAD
    const int gen = ++loadGeneration;
    ++loadingCount;
    loadError = {};
    std::shared_ptr<juce::MemoryBlock> st;
    if (state != nullptr) st = std::make_shared<juce::MemoryBlock> (*state);
    if (onInstrumentChanged) onInstrumentChanged();

    auto flag = alive;
    scanner->formatManager.createPluginInstanceAsync (desc, preparedRate, preparedBlock,
        [this, flag, gen, st, desc, showWindowWhenLoaded] (std::unique_ptr<juce::AudioPluginInstance> inst, const juce::String& err)
        {
            if (! *flag) return;
            --loadingCount;
            if (gen != loadGeneration) return;   // another one was chosen while loading
            if (inst == nullptr)
            {
                loadError = "Could not load " + desc.name + (err.isNotEmpty() ? ": " + err : juce::String());
                pendingInnerXml.reset();
                if (onInstrumentChanged) onInstrumentChanged();
                return;
            }
            installInner (std::move (inst), st.get());
            // loaded from the menu, or our editor is open while the project loads: open its window right away
            if (showWindowWhenLoaded || (editorsOpen > 0 && openSynthWithEditor.load())) showSynthWindow();
        });
}

void LinkHostProcessor::installInner (std::unique_ptr<juce::AudioPluginInstance> inst, const juce::MemoryBlock* state)
{
    const bool reopenWindow = synthWindow != nullptr;
    closeSynthWindow();

    // stereo on the main output if the synth agrees; inputs (side-chain) get silence
    auto layout = inst->getBusesLayout();
    if (! layout.outputBuses.isEmpty())
    {
        layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        inst->setBusesLayout (layout);
    }
    inst->enableAllBuses();
    if (state != nullptr && state->getSize() > 0)
        inst->setStateInformation (state->getData(), (int) state->getSize());

    inst->setNonRealtime (isNonRealtime());
    inst->setRateAndBufferSizeDetails (preparedRate, preparedBlock);
    if (prepared) inst->prepareToPlay (preparedRate, preparedBlock);
    juce::AudioBuffer<float> nb (juce::jmax (2, inst->getTotalNumInputChannels(), inst->getTotalNumOutputChannels()), preparedBlock);
    inst->addListener (this);

    std::unique_ptr<juce::AudioPluginInstance> old;
    {
        const juce::ScopedLock sl (stateLock);
        const juce::SpinLock::ScopedLockType il (innerLock);
        old = std::move (inner);
        inner = std::move (inst);
        std::swap (innerBuffer, nb);
        for (auto& t : target) t = nullptr;
        for (auto& t : targetIndex) t = -1;
        pendingInnerXml.reset();
    }
    if (old != nullptr)
    {
        old->removeListener (this);
        old->releaseResources();
        old.reset();
    }

    for (auto& n : noisyParam) n = false;
    dawMode = dynamic_cast<DawTrackInstrument*> (inner.get()) != nullptr
           || dynamic_cast<CubaseQuickControls*> (inner.get()) != nullptr;
    quickControls = dynamic_cast<CubaseQuickControls*> (inner.get()) != nullptr;
    innerTail = inner->getTailLengthSeconds();
    setLatencySamples (inner->getLatencySamples());
    resolveTargets (true);
    debugText ("loaded " + inner->getName() + " params " + juce::String (inner->getParameters().size())
               + " latency " + juce::String (inner->getLatencySamples()));
    if (reopenWindow) showSynthWindow();
    if (onInstrumentChanged) onInstrumentChanged();
}

void LinkHostProcessor::unloadInstrument()
{
    JUCE_ASSERT_MESSAGE_THREAD
    ++loadGeneration;
    closeSynthWindow();
    std::unique_ptr<juce::AudioPluginInstance> old;
    {
        const juce::ScopedLock sl (stateLock);
        const juce::SpinLock::ScopedLockType il (innerLock);
        old = std::move (inner);
        for (auto& t : target) t = nullptr;
        for (auto& t : targetIndex) t = -1;
        pendingInnerXml.reset();
    }
    if (old != nullptr)
    {
        old->removeListener (this);
        old->releaseResources();
    }
    dawMode = false;
    quickControls = false;
    innerTail = 0.0;
    setLatencySamples (0);
    resolveTargets (false);
    if (onInstrumentChanged) onInstrumentChanged();
}

bool LinkHostProcessor::hostIsCubase() const
{
    if (cubaseForTest) return true;
    const juce::PluginHostType host;
    return wrapperType == wrapperType_VST3 && (host.isCubase() || host.isNuendo());
}

bool LinkHostProcessor::canUseDawInstrument()
{
    ReaperFxApi api;
    return makeReaperFxApi (api) || hostIsCubase();
}

void LinkHostProcessor::useDawInstrument()
{
    JUCE_ASSERT_MESSAGE_THREAD
    ReaperFxApi api;
    if (! makeReaperFxApi (api))
    {
        if (! hostIsCubase()) return;
        // Cubase: Quick Controls of the selected track via the MIDI Remote script; fader N = Quick Control N
        ++loadGeneration;
        installInner (std::make_unique<CubaseQuickControls> (*port), nullptr);
        for (int r = 0; r < kNumRows; ++r)
            if (! rowResolved (r)) bindRow (r, r);   // bindings of another source do not apply here
        claimByUser();
        return;
    }
    ++loadGeneration;
    auto d = std::make_unique<DawTrackInstrument> (api);
    auto flag = alive;
    // FX added, removed or moved on the track: rebuild (bindings follow by FX GUID + parameter index)
    d->onStructureChanged = [this, flag] { if (*flag && dawMode.load()) useDawInstrument(); };
    installInner (std::move (d), nullptr);
}

void LinkHostProcessor::showSynthWindow()
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (inner == nullptr) return;
    if (auto* d = dynamic_cast<DawTrackInstrument*> (inner.get()))
    {
        int idx = -1;
        for (int r = 0; r < kNumRows && idx < 0; ++r) idx = targetIndex[r].load();
        d->showFxWindowForParam (idx);
        return;
    }
    if (synthWindow != nullptr) { synthWindow->toFront (true); return; }
    auto* ed = inner->createEditorAndMakeActive();
    if (ed == nullptr) ed = new juce::GenericAudioProcessorEditor (*inner);
    auto flag = alive;
    synthWindow = std::make_unique<SynthWindow> (ed, inner->getName() + (trackName.isNotEmpty() ? " — " + trackName : juce::String()),
                                                 [this, flag] { if (*flag) closeSynthWindow(); });
    synthWindow->onMoved = [this] (juce::Point<int> p) { synthPos = p; synthPosValid = true; };
    if (synthPosValid)   // same place as last time, if that is still on a screen
        if (juce::Desktop::getInstance().getDisplays().getDisplayForPoint ((synthPos + juce::Point<int> (40, 20)).toFloat()) != nullptr)
            synthWindow->setTopLeftPosition (synthPos);
}

void LinkHostProcessor::editorOpened()
{
    JUCE_ASSERT_MESSAGE_THREAD
    ++editorsOpen;
    if (openSynthWithEditor.load() && inner != nullptr && ! dawMode.load())
    {
        auto flag = alive;   // after the host has shown our editor, so the synth window ends up on top
        juce::MessageManager::callAsync ([this, flag] { if (*flag && editorsOpen > 0 && inner != nullptr) showSynthWindow(); });
    }
}

void LinkHostProcessor::editorClosed()
{
    JUCE_ASSERT_MESSAGE_THREAD
    editorsOpen = juce::jmax (0, editorsOpen - 1);
    if (editorsOpen == 0 && openSynthWithEditor.load())
        closeSynthWindow();
}

void LinkHostProcessor::closeSynthWindow()
{
    if (synthWindow == nullptr) return;
    synthPos = synthWindow->getPosition();
    synthPosValid = true;
    synthWindow->clearContentComponent();   // deletes the synth editor before the synth
    synthWindow.reset();
}

juce::StringArray LinkHostProcessor::instrumentParamNames() const
{
    juce::StringArray names;
    if (inner != nullptr)
        for (auto* p : inner->getParameters())
            names.add (p->getName (64));
    return names;
}

std::unique_ptr<juce::XmlElement> LinkHostProcessor::innerToXml()
{
    // the caller holds stateLock
    if (inner == nullptr)
        return pendingInnerXml != nullptr ? std::make_unique<juce::XmlElement> (*pendingInnerXml) : nullptr;
    auto e = std::make_unique<juce::XmlElement> ("Instrument");
    e->addChildElement (inner->getPluginDescription().createXml().release());
    juce::MemoryBlock mb;
    inner->getStateInformation (mb);
    e->setAttribute ("state", mb.toBase64Encoding());
    return e;
}

//==============================================================================
// Mapping rows
void LinkHostProcessor::resolveTargets (bool pullValues)
{
    JUCE_ASSERT_MESSAGE_THREAD
    auto& pr = presets[currentPreset];
    int idx[kNumRows];
    juce::AudioProcessorParameter* ptr[kNumRows] {};
    if (inner != nullptr)
    {
        const auto& params = inner->getParameters();
        for (int r = 0; r < kNumRows; ++r)
        {
            const auto& rr = pr.rows[r];
            idx[r] = -1;
            if (! rr.hasParam()) continue;
            if (rr.paramId.isNotEmpty())
                for (int i = 0; i < params.size() && idx[r] < 0; ++i)
                    if (auto* h = dynamic_cast<juce::HostedAudioProcessorParameter*> (params[i]))
                        if (h->getParameterID() == rr.paramId) idx[r] = i;
            if (idx[r] < 0 && juce::isPositiveAndBelow (rr.paramIndex, params.size())
                && (rr.paramName.isEmpty() || params[rr.paramIndex]->getName (64) == rr.paramName))
                idx[r] = rr.paramIndex;
            if (idx[r] < 0 && rr.paramName.isNotEmpty())
                for (int i = 0; i < params.size() && idx[r] < 0; ++i)
                    if (params[i]->getName (64) == rr.paramName) idx[r] = i;
            if (idx[r] >= 0)
            {
                ptr[r] = params[idx[r]];
                // the synth may rename a parameter (Omnisphere: "Param 0" -> "Level (p1)" after loading)
                pr.rows[r].paramName = ptr[r]->getName (64);
                pr.rows[r].paramIndex = idx[r];
            }
        }
    }
    else
        for (auto& i : idx) i = -1;

    {
        const juce::SpinLock::ScopedLockType il (innerLock);
        for (int r = 0; r < kNumRows; ++r) { target[r] = ptr[r]; targetIndex[r] = idx[r]; }
    }
    for (int s = 0; s < kNumSlots; ++s)
    {
        int found = -1;
        for (int r = 0; r < kNumRows && found < 0; ++r) if (pr.rows[r].source == s) found = r;
        slotRow[s] = found;
    }

    if (pullValues)
        for (int r = 0; r < kNumRows; ++r)
            if (ptr[r] != nullptr)
            {
                const float v = ptr[r]->getValue();
                pushedValue[r] = v;
                pushedMs[r] = msNow();
                synthEcho[r] = -1.0f;
                if (std::abs (values[r]->get() - v) > 1.0e-5f)
                    values[r]->setValueNotifyingHost (v);
            }
}

void LinkHostProcessor::bindRow (int r, int paramIndex)
{
    if (! juce::isPositiveAndBelow (r, kNumRows)) return;
    auto& rr = row (r);
    if (paramIndex < 0 || inner == nullptr || paramIndex >= inner->getParameters().size())
        rr.clearParam();
    else
    {
        auto* p = inner->getParameters()[paramIndex];
        rr.paramIndex = paramIndex;
        rr.paramName = p->getName (64);
        rr.paramId = {};
        if (auto* h = dynamic_cast<juce::HostedAudioProcessorParameter*> (p)) rr.paramId = h->getParameterID();
    }
    resolveTargets (true);
    ui.presetsChangedExternally();
    for (auto& v : lastSent14) v = -1;   // motors follow the new binding
}

void LinkHostProcessor::setRowSource (int r, int source)
{
    if (! juce::isPositiveAndBelow (r, kNumRows)) return;
    row (r).source = juce::jlimit (-1, kNumSlots - 1, source);
    resolveTargets (false);
    for (auto& v : lastSent14) v = -1;
}

juce::String LinkHostProcessor::rowParamText (int r) const
{
    const auto& rr = presets[currentPreset].rows[r];
    const int i = targetIndex[r].load();
    if (i >= 0 && inner != nullptr) return inner->getParameters()[i]->getName (64);
    if (rr.hasParam()) return rr.paramName + (inner != nullptr ? " (missing)" : "");
    return {};
}

juce::String LinkHostProcessor::slotParamName (int slot) const
{
    if (! juce::isPositiveAndBelow (slot, kNumRows)) return {};
    const int i = targetIndex[slot].load();
    if (i >= 0 && inner != nullptr) return inner->getParameters()[i]->getName (64);
    return presets[currentPreset].rows[slot].paramName;
}

juce::String LinkHostProcessor::rowValueText (int r) const
{
    const int i = targetIndex[r].load();
    if (i >= 0 && inner != nullptr)
    {
        auto* p = inner->getParameters()[i];
        return (p->getCurrentValueAsText() + " " + p->getLabel()).trim();
    }
    return juce::String (juce::roundToInt (values[r]->get() * 127.0f));
}

void LinkHostProcessor::startParamLearn (int r)
{
    for (auto& n : noisyParam) n = false;
    learnParam = -1;
    learnStartMs = msNow();
    learnRow = r;
}

// The synth's answer to our value is an echo even if the synth rounded it (parameter step quantisation,
// range normalisation): the first answer within 1 s that differs by no more than kQuantTol is remembered as
// "how the synth stores our value" and later compared with it. Otherwise ~200 ms later polling returned
// the rounded value into Value N and the motor got a second target some LSB away while
// still travelling to the first one (buzzing after a timeline jump). Any thread.
bool LinkHostProcessor::isSynthEcho (int r, float v, int64_t now) noexcept
{
    const float pushed = pushedValue[r].load();
    if (std::abs (v - pushed) < 1.0e-4f) return true;
    const float e = synthEcho[r].load();
    if (e >= 0.0f) return std::abs (v - e) < 1.0e-4f;
    if (now - pushedMs[r].load() < 1000 && std::abs (v - pushed) <= kQuantTol)
    {
        synthEcho[r] = v;
        return true;
    }
    return false;
}

void LinkHostProcessor::pushToSynth (int r, float v)
{
    if (auto* t = target[r])
    {
        pushedValue[r] = v;
        pushedMs[r] = msNow();
        synthEcho[r] = -1.0f;   // the synth's answer to this value not seen yet
        t->setValue (v);
    }
}

//==============================================================================
// Hosted synth listener: called from any thread (synth GUI, audio, AU events), atomics only
void LinkHostProcessor::audioProcessorParameterChanged (juce::AudioProcessor*, int index, float v)
{
    const auto now = msNow();
    bool echo = false;
    for (int r = 0; r < kNumRows; ++r)
    {
        if (targetIndex[r].load() != index) continue;
        // our own value (or a late echo while we are moving the parameter): do not send it back
        if (now - pushedMs[r].load() < 150 || isSynthEcho (r, v, now)) { echo = true; continue; }
        synthValue[r] = v;
        synthSeq[r].fetch_add (1);
    }
    if (learnRow.load() >= 0 && ! echo && juce::isPositiveAndBelow (index, kMaxLearnParams))
    {
        if (now - learnStartMs.load() < kLearnSettleMs) noisyParam[index] = true;   // changes by itself (LFO, meter)
        else if (! noisyParam[index].load())
        {
            int expected = -1;
            learnParam.compare_exchange_strong (expected, index);
        }
    }
}

void LinkHostProcessor::audioProcessorChanged (juce::AudioProcessor*, const juce::AudioProcessorListener::ChangeDetails& d)
{
    if (d.latencyChanged) latencyDirty = true;
    if (d.programChanged || d.nonParameterStateChanged || d.parameterInfoChanged) resyncAll = true;
    if (d.parameterInfoChanged) paramInfoDirty = true;
}

void LinkHostProcessor::audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int index)
{
    for (int r = 0; r < kNumRows; ++r)
        if (targetIndex[r].load() == index) { synthGesture[r] = true; synthGestureSeq[r].fetch_add (1); }
}

void LinkHostProcessor::audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int index)
{
    for (int r = 0; r < kNumRows; ++r)
        if (targetIndex[r].load() == index) { synthGesture[r] = false; synthGestureSeq[r].fetch_add (1); }
}

// Message thread, 100 Hz: synth -> Value N (-> motor via processBlock)
void LinkHostProcessor::syncFromSynth()
{
    const auto now = msNow();
    // poll bound parameters (for synths that do not report changes): 20 ms, getValue() only
    const bool poll = resyncAll.exchange (false) || now - lastPollMs >= 20;
    if (poll) lastPollMs = now;

    for (int r = 0; r < kNumRows; ++r)
    {
        const int src = presets[currentPreset].rows[r].source;
        const bool handHeld = rowUiGesture[r] || (src >= 0 && (slotTouched[src].load() || uiGesture[src]));

        // gesture in the synth window -> gesture on Value N (Touch/Latch write automation)
        const auto gseq = synthGestureSeq[r].load();
        if (gseq != seenSynthGestureSeq[r])
        {
            seenSynthGestureSeq[r] = gseq;
            const bool g = synthGesture[r].load();
            if (g && ! rowGestureFromSynth[r])      { rowGestureFromSynth[r] = true;  beginRowGesture (r); }
            else if (! g && rowGestureFromSynth[r]) { rowGestureFromSynth[r] = false; endRowGesture (r); }
        }

        float v = -1.0f;
        const auto seq = synthSeq[r].load();
        if (seq != seenSynthSeq[r]) { seenSynthSeq[r] = seq; v = synthValue[r].load(); }
        else if (poll && targetIndex[r].load() >= 0 && now - pushedMs[r].load() > 150)
        {
            // the synth did not report it (synth preset, some VST3): compare the value ourselves
            if (auto* t = target[r])
            {
                const float cur = t->getValue();
                if (! isSynthEcho (r, cur, now)) v = cur;
            }
        }
        if (v < 0.0f || handHeld) continue;   // a hand on the fader wins

        // the audio thread will not send this value back to the synth. Do NOT set pushedMs: the value came FROM the synth,
        // there will be no echo of it. Setting pushedMs = now here made the next 150 ms of synth knob movement
        // count as "echo" and get dropped, so the faders moved in steps every 150-200 ms.
        pushedValue[r] = v;
        synthEcho[r] = -1.0f;
        if (std::abs (values[r]->get() - v) > 1.0e-5f)
        {
            valueFromSynth[r] = true;
            values[r]->setValueNotifyingHost (v);
        }
    }

    // Value N -> synth when the host does not call processBlock (transport stopped, track inactive)
    if (now - lastAudioMs.load() > 100)
    {
        const juce::SpinLock::ScopedLockType il (innerLock);
        for (int r = 0; r < kNumRows; ++r)
            if (target[r] != nullptr && std::abs (values[r]->get() - pushedValue[r].load()) > 1.0e-6f)
                pushToSynth (r, values[r]->get());
    }
}

//==============================================================================
void LinkHostProcessor::sendToMotor (int slot, int ch0, int cc, int v14, float norm, bool hiRes, uint64_t when, char why) noexcept
{
    if (isolatedForTest.load()) {}
    else port->sendCC14 (ch0, cc, v14, hiRes, when);
    const auto n = motorLogWrite.fetch_add (1);
    auto& l = motorLog[n % kLogSize];
    l.e = { juce::Time::getMillisecondCounterHiRes(), slot, v14, why };
    l.seq.store (n + 1, std::memory_order_release);
}

void LinkHostProcessor::drainMotorLog (std::vector<MotorEvent>& out)
{
    const auto w = motorLogWrite.load();
    if (w - motorLogRead > kLogSize) motorLogRead = w - kLogSize;
    for (; motorLogRead < w; ++motorLogRead)
    {
        auto& l = motorLog[motorLogRead % kLogSize];
        if (l.seq.load (std::memory_order_acquire) != motorLogRead + 1) break;
        out.push_back (l.e);
    }
}

//==============================================================================
float LinkHostProcessor::slotNorm (int slot) const
{
    const int r = slotRow[slot].load();
    return r >= 0 ? values[r]->get() : freeValue[slot].load();
}

int LinkHostProcessor::value7 (int slot) const
{
    if (slot == kEncSlot) return juce::roundToInt (slotNorm (slot) * 127.0f);
    return value14 (slot) >> 7;
}

void LinkHostProcessor::beginRowGesture (int r)
{
    if (rowGestureDepth[r]++ == 0) values[r]->beginChangeGesture();
}

void LinkHostProcessor::endRowGesture (int r)
{
    if (rowGestureDepth[r] <= 0) return;
    if (--rowGestureDepth[r] == 0) values[r]->endChangeGesture();
}

void LinkHostProcessor::rowBeginGesture (int r)
{
    if (rowUiGesture[r]) return;
    rowUiGesture[r] = true;
    beginRowGesture (r);
    const int s = row (r).source;
    if (s >= 0 && s < kNumFaders) ui.setTouch (s, true);
}

void LinkHostProcessor::rowSetValue (int r, float norm)
{
    values[r]->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, norm));
}

void LinkHostProcessor::rowEndGesture (int r)
{
    if (! rowUiGesture[r]) return;
    rowUiGesture[r] = false;
    endRowGesture (r);
    const int s = row (r).source;
    if (s >= 0 && s < kNumFaders) ui.setTouch (s, false);
}

void LinkHostProcessor::applyPreset (bool)
{
    currentPreset = juce::jlimit (0, kNumPresets - 1, currentPreset);
    auto& p = presets[currentPreset];
    for (int i = 0; i < kNumFaders; ++i) activeCC[i] = juce::jlimit (0, 127, p.faderCC[i]);
    activeCC[kEncSlot] = juce::jlimit (0, 127, p.encCC);
    activeCh = juce::jlimit (0, 15, p.channel);
    // a preset also changes the synth parameter bindings: values come from the synth, motors follow them
    resolveTargets (true);
    presetSeq.fetch_add (1);
    ui.presetsChangedExternally();
}

void LinkHostProcessor::applyPresetFromUser (bool allPresets)
{
    applyPreset (true);
    dirtyPresets |= allPresets ? (uint16_t) 0x3FF : (uint16_t) (1u << currentPreset);
    lastUserEditMs = juce::Time::getMillisecondCounter();
}

//==============================================================================
// SysEx to MidiShip-M: F0 7D 4D 53 <cmd> <args> F7 (SYSEX.md)
void LinkHostProcessor::sendDeviceCommand (std::initializer_list<uint8_t> cmdAndArgs)
{
    std::vector<uint8_t> m { 0x7D, 0x4D, 0x53 };
    for (auto b : cmdAndArgs) m.push_back (b & 0x7F);
    port->sendSysEx (m.data(), m.size());
}

void LinkHostProcessor::sysexFromDevice (const uint8_t* d, size_t n)
{
    if (isolatedForTest.load()) return;
    if (n < 4 || d[0] != 0x7D || d[1] != 0x4D || d[2] != 0x53) return;
    std::lock_guard<std::mutex> g (dumpLock);
    if (d[3] == 0x46 && n >= 4 + 1 + kNumPresets * 6) { pendingDump.assign (d + 4, d + n); dumpReady = true; }
    if (d[3] == 0x47)                                 { pendingIdentity.assign (d + 4, d + n); identityReady = true; }
}

void LinkHostProcessor::syncToDevice()
{
    const bool conn = port->isConnected();
    if (conn && ! wasConnected)
    {
        sendDeviceCommand ({ 0x07 });   // IDENTITY_REQ
        sendDeviceCommand ({ 0x06 });   // DUMP_REQUEST: the device is the master
    }
    wasConnected = conn;

    if (identityReady.exchange (false))
    {
        std::lock_guard<std::mutex> g (dumpLock);
        juce::StringArray v;
        for (auto b : pendingIdentity) v.add (juce::String ((int) b));
        deviceFirmware = v.joinIntoString (".");
        deviceSysEx = true;
    }
    if (dumpReady.exchange (false))
    {
        std::vector<uint8_t> d;
        { std::lock_guard<std::mutex> g (dumpLock); d = pendingDump; }
        currentPreset = juce::jlimit (0, kNumPresets - 1, (int) d[0]);
        for (int p = 0; p < kNumPresets; ++p)
        {
            const uint8_t* r = d.data() + 1 + p * 6;
            presets[p].channel = juce::jlimit (0, 15, (int) r[0]);
            for (int f = 0; f < kNumFaders; ++f) presets[p].faderCC[f] = r[1 + f] & 0x7F;
            presets[p].encCC = r[5] & 0x7F;
        }
        deviceSysEx = true;
        dirtyPresets = 0;
        pushedPreset = currentPreset;
        applyPreset (true);
    }

    const auto now = juce::Time::getMillisecondCounter();
    const bool pending = dirtyPresets != 0 || currentPreset != pushedPreset;
    if (! pending || ui.mode == ShipUi::Mode::edit || now - lastUserEditMs < 500) return;

    if (conn)
    {
        for (int p = 0; p < kNumPresets; ++p)
        {
            if (! (dirtyPresets & (1u << p))) continue;
            const auto& pr = presets[p];
            for (int f = 0; f < kNumFaders; ++f)
                sendDeviceCommand ({ 0x01, (uint8_t) p, (uint8_t) f, (uint8_t) pr.faderCC[f] });
            sendDeviceCommand ({ 0x02, (uint8_t) p, (uint8_t) pr.encCC });
            sendDeviceCommand ({ 0x03, (uint8_t) p, (uint8_t) pr.channel });
        }
        if (currentPreset != pushedPreset) sendDeviceCommand ({ 0x04, (uint8_t) currentPreset });
        sendDeviceCommand ({ 0x05 });
    }
    if (deviceIp.isNotEmpty()) pushHttp (dirtyPresets);
    dirtyPresets = 0;
    pushedPreset = currentPreset;
}

void LinkHostProcessor::pushHttp (uint16_t mask)
{
    juce::DynamicObject::Ptr root = new juce::DynamicObject();
    juce::Array<juce::var> arr;
    for (int p = 0; p < kNumPresets; ++p)
    {
        if (! (mask & (1u << p))) continue;
        juce::DynamicObject::Ptr o = new juce::DynamicObject();
        o->setProperty ("id", p);
        juce::Array<juce::var> f;
        for (int i = 0; i < kNumFaders; ++i) f.add (presets[p].faderCC[i]);
        o->setProperty ("faders", f);
        o->setProperty ("encoder", presets[p].encCC);
        o->setProperty ("midiChannel", presets[p].channel);
        arr.add (juce::var (o.get()));
    }
    root->setProperty ("presets", arr);
    root->setProperty ("currentPreset", currentPreset);
    const auto body = juce::JSON::toString (juce::var (root.get()), true);
    auto ip = deviceIp.trim();
    if (! ip.startsWithIgnoreCase ("http")) ip = "http://" + ip;
    const juce::URL url (ip + "/api/set");
    auto state = httpState;
    *state = 3;
    juce::Thread::launch ([url, body, state]
    {
        int status = 0;
        auto in = url.withPOSTData (body).createInputStream (
            juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                .withExtraHeaders ("Content-Type: application/json")
                .withConnectionTimeoutMs (2500)
                .withStatusCode (&status));
        *state = (in != nullptr && status == 200) ? 1 : 2;
    });
}

int LinkHostProcessor::deviceChannel() const
{
    const int c = devCh.load();
    return c >= 0 ? c : activeCh.load();
}

int LinkHostProcessor::deviceCcFor (int slot) const
{
    const int c = slot < kNumFaders ? devCC[slot].load() : devEncCC.load();
    return c >= 0 ? c : activeCC[slot].load();
}

void LinkHostProcessor::followDevice()
{
    const auto seq = devMapSeq.load();
    if (seq == seenDevMapSeq || ui.mode != ShipUi::Mode::normal) return;
    seenDevMapSeq = seq;

    auto& p = presets[currentPreset];
    bool changed = false;
    auto set = [&changed] (int& dst, int v) { if (v >= 0 && dst != v) { dst = v; changed = true; } };
    for (int f = 0; f < kNumFaders; ++f) set (p.faderCC[f], devCC[f].load());
    set (p.encCC, devEncCC.load());
    set (p.channel, devCh.load());
    bool lsb = false;
    for (auto& l : lsbSeen) lsb = lsb || l.load();
    if (lsb && ! cc14.load()) { cc14 = true; changed = true; }
    if (changed) applyPreset (true);
}

//==============================================================================
void LinkHostProcessor::uiBeginGesture (int slot)
{
    if (uiGesture[slot]) return;
    uiGesture[slot] = true;
    uiGestureRow[slot] = slotRow[slot].load();
    if (uiGestureRow[slot] >= 0) beginRowGesture (uiGestureRow[slot]);
    if (slot < kNumFaders) ui.setTouch (slot, true);
}

void LinkHostProcessor::uiSetValue (int slot, float norm)
{
    userMoveSeq[slot].fetch_add (1);
    norm = juce::jlimit (0.0f, 1.0f, norm);
    const int r = slotRow[slot].load();
    if (r >= 0) values[r]->setValueNotifyingHost (norm);
    else        freeValue[slot] = norm;
}

void LinkHostProcessor::uiEndGesture (int slot)
{
    if (! uiGesture[slot]) return;
    uiGesture[slot] = false;
    if (uiGestureRow[slot] >= 0) endRowGesture (uiGestureRow[slot]);
    uiGestureRow[slot] = -1;
    if (slot < kNumFaders) ui.setTouch (slot, false);
}

void LinkHostProcessor::setSlotValueFromDevice (int slot, float norm)
{
    userMoveSeq[slot].fetch_add (1);
    const int r = slotRow[slot].load();
    if (r >= 0) values[r]->setValueNotifyingHost (norm);
    else        freeValue[slot] = norm;
}

//==============================================================================
void LinkHostProcessor::processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi)
{
    const juce::SpinLock::ScopedLockType pl (processLock);
    processInternal (audio, midi, false);
}

void LinkHostProcessor::processInternal (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi, bool idle)
{
    juce::ScopedNoDenormals noDenormals;
    if (! idle) lastAudioMs = msNow();
    const bool daw = passesThrough() || idle;   // idle: nothing is rendered
    if (! daw) audio.clear();   // DAW instrument: the track's audio passes through untouched

    // --- the moment this buffer refers to ---
    const uint64_t now = MidiShipPort::nowHostTime();
    uint64_t when = now;
    bool haveHost = false;
    if (useHostTime.load() && ! idle)
        if (auto* ph = getPlayHead())
            if (auto pos = ph->getPosition())
                if (auto ns = pos->getHostTimeNs())
                {
                    const auto t = MidiShipPort::nanosToHostTime (*ns);
                    const auto leadNs = MidiShipPort::hostTimeToNanos ((int64_t) t - (int64_t) now);
                    if (leadNs > -50'000'000LL && leadNs < 500'000'000LL) { when = t; haveHost = true; }
                }
    hostTimeAvailable = haveHost;
    bool playing = false;
    if (! idle)
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
            playing = pos->getIsPlaying();
    if (haveHost)
    {
        const auto leadMs = (float) MidiShipPort::hostTimeToNanos ((int64_t) when - (int64_t) now) / 1.0e6f;
        measuredLeadMs = measuredLeadMs.load() * 0.95f + leadMs * 0.05f;
    }
    const auto offMs = latencyMs.load();
    if (offMs != 0.0f)
    {
        const auto delta = MidiShipPort::nanosToHostTime ((uint64_t) (std::abs (offMs) * 1.0e6f));
        when = offMs > 0 ? when + delta : (when > delta ? when - delta : 0);
    }

    const int  ch0  = activeCh.load();
    const int  dch0 = deviceChannel();
    const bool hi14 = cc14.load();
    if (learnSlot.load() >= 0)
        for (const auto m : midi)
            if (m.getMessage().getRawDataSize() == 3)
                learnFeed (m.getMessage().getRawData()[0], m.getMessage().getRawData()[1], m.getMessage().getRawData()[2]);

    // --- Follow selected track: live MIDI from the device on this track's input = this track drives ---
    const bool follow = followTrack.load();
    if (follow)
    {
        const auto ms = msNow();
        auto recent = [ms] (int64_t t) { return t != 0 && ms - t < 300; };
        bool claim = false;
        for (const auto m : midi)
        {
            const auto msg = m.getMessage();
            if (msg.getChannel() - 1 != dch0) continue;
            if ((msg.isNoteOn (true) || msg.isNoteOff()) && msg.getNoteNumber() >= 0x68 && msg.getNoteNumber() < 0x68 + kNumFaders)
                claim = recent (hwTouchMs[msg.getNoteNumber() - 0x68].load());
            else if (msg.isController())
                for (int i = 0; i < kNumSlots && ! claim; ++i)
                {
                    const int dcc = deviceCcFor (i), n = msg.getControllerNumber();
                    claim = (n == dcc || (i < kNumFaders && n == dcc + 32)) && recent (rxTimeMs[i].load());
                }
            if (claim) break;
        }
        if (claim) port->claimOwner (this);
    }
    const bool driving = ! follow || port->isOwner (this);
    const auto oseq = port->getOwnerSeq();
    if (oseq != seenOwnerSeqAudio || driving != wasDriving)
    {
        if (driving && ! wasDriving)
            for (int i = 0; i < kNumFaders; ++i)
            {
                lastSent14[i] = -1;
                // the hand's last value is no echo any more: the motors stood on another track meanwhile
                // (a fader moved by hand on this track, then another track and back: fader 1 stayed where it was)
                echoValue14[i] = -1;
            }
        seenOwnerSeqAudio = oseq;
        wasDriving = driving;
    }

    // --- track input: touch notes 104-107 and fader/encoder CCs do not reach the synth ---
    auto& out = scratch;
    out.clear();
    for (const auto m : midi)
    {
        const auto msg = m.getMessage();
        const int c0 = msg.getChannel() - 1;
        bool drop = false;
        if ((msg.isNoteOn (true) || msg.isNoteOff()) && msg.getNoteNumber() >= 0x68 && msg.getNoteNumber() < 0x68 + kNumFaders)
            drop = (c0 == dch0 || c0 == ch0);
        else if (msg.isController())
        {
            const int n = msg.getControllerNumber();
            for (int i = 0; i < kNumSlots && ! drop; ++i)
            {
                const bool pairs = i < kNumFaders && hi14;
                for (int k = 0; k < 2 && ! drop; ++k)
                {
                    const int cc = k == 0 ? activeCC[i].load() : deviceCcFor (i);
                    const int c  = k == 0 ? ch0 : dch0;
                    if (c0 == c && (n == cc || (pairs && n == cc + 32))) drop = true;
                }
            }
        }
        if (! drop) out.addEvent (msg, m.samplePosition);
    }

    // --- preset change / Send All CC ---
    const auto pseq = presetSeq.load();
    const bool presetChanged = pseq != seenPresetSeq;
    seenPresetSeq = pseq;
    const auto aseq = sendAllSeq.load();
    const bool sendAll = aseq != seenSendAllSeq;
    seenSendAllSeq = aseq;

    // --- slot values -> MidiShip-M motor (and CC to the synth for slots without a parameter) ---
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    const int refresh = refreshMs.load();
    const bool thru = thruToInstrument.load() || kMidiFxBuild;   // MIDI FX: CCs are the whole point
    const bool editing = ui.mode == ShipUi::Mode::edit;

    bool encAutoSent = false;   // the encoder was sent to the device not by hand: bring the device screen back to the faders
    for (int i = 0; i < kNumSlots; ++i)
    {
        const bool fader = i < kNumFaders;
        const int r   = slotRow[i].load();
        const bool toParam = r >= 0 && targetIndex[r].load() >= 0;
        const int cc  = activeCC[i].load();
        const int dcc = deviceCcFor (i);
        const bool hi  = fader && hi14 && cc + 32 <= 127;
        const bool dhi = fader && hi14 && dcc + 32 <= 127;
        const float norm = slotNorm (i);
        const int v14 = juce::roundToInt (norm * 16383.0f);

        if (presetChanged && fader) lastSent14[i] = -1;
        if (lastSent14[i] < 0) motorSent14[i] = -1;   // new preset = new parameters: motors follow them

        const bool initial = lastSent14[i] < 0;
        const bool changed = initial || (hi || dhi ? v14 != lastSent14[i] : (v14 >> 7) != (lastSent14[i] >> 7));
        const bool touched = slotTouched[i].load();
        const bool fromHwRecently = nowMs - (double) rxTimeMs[i].load() < kHwQuietMs;

        if (changed || sendAll)
        {
            const int echo = echoValue14[i].load();
            const bool isEcho = ! sendAll && echo >= 0 && std::abs (v14 - echo) <= (dhi ? 2 : 128);
            if (! isEcho) echoValue14[i] = -1;
            const bool encInitial = ! fader && initial;
            const char why = sendAll ? 'S' : initial ? 'I' : (r >= 0 && valueFromSynth[r].exchange (false)) ? 'F' : 'A';
            // small correction from the synth while the motor still travels after a big jump: do not move the target,
            // send it once the motor has arrived (kSettleMs)
            const bool settling = fader && why == 'F' && motorSent14[i] >= 0
                               && std::abs (v14 - motorSent14[i]) < 256 && nowMs - motorBigMs[i] < kSettleMs;
            if (settling)
                motorPending[i] = true;
            // encoder during Play (automation/synth): not sent to the device; the firmware switches the screen to the encoder
            // on every encoder CC and it flipped back and forth. The synth and our GUI update as usual.
            else if (! fader && playing && ! sendAll && ! uiGesture[i])
                encHeldWhilePlaying = true;
            else if (driving && ! touched && ! isEcho && ! fromHwRecently && ! encInitial)
            {
                motorDue[i] = false;
                sendToMotor (i, dch0, dcc, v14, norm, dhi, when, why);
                if (! fader && ! uiGesture[i]) encAutoSent = true;
                // "big jump" = only jump/automation/start, not a synth knob turn (otherwise a fast turn
                // enabled the deferred settle and the motor waited 400 ms)
                if (why != 'F' && (motorSent14[i] < 0 || std::abs (v14 - motorSent14[i]) > 1024)) motorBigMs[i] = nowMs;
                motorSent14[i] = v14;
                motorPending[i] = false;
            }
            // held back (hand on the fader, or the device has just sent its position): the value was marked as sent,
            // so a jump of automation got lost until the next change (Logic: 0 -> max did not move the motor).
            // Send it as soon as the fader is free again.
            if (fader && driving && ! isEcho && (touched || fromHwRecently)) motorDue[i] = true;
            if (thru && ! editing && ! toParam && ! initial)
            {
                out.addEvent (juce::MidiMessage::controllerEvent (ch0 + 1, cc, v14 >> 7), 0);
                if (hi) out.addEvent (juce::MidiMessage::controllerEvent (ch0 + 1, cc + 32, v14 & 0x7F), 0);
            }
            lastSent14[i] = v14;
            lastSendMs[i] = nowMs;
        }
        else if (! fader && encHeldWhilePlaying && ! playing)   // stop: send the current encoder value once
        {
            encHeldWhilePlaying = false;
            if (driving && ! touched) { sendToMotor (i, dch0, dcc, v14, norm, dhi, when, 'P'); motorSent14[i] = v14; encAutoSent = true; }
        }
        else if (fader && motorDue[i] && driving && ! touched && ! fromHwRecently)
        {
            motorDue[i] = false;
            if (motorSent14[i] < 0 || std::abs (v14 - motorSent14[i]) > 16)
            {
                sendToMotor (i, dch0, dcc, v14, norm, dhi, when, 'D');
                if (motorSent14[i] < 0 || std::abs (v14 - motorSent14[i]) > 1024) motorBigMs[i] = nowMs;
                motorSent14[i] = v14;
            }
        }
        else if (motorPending[i] && nowMs - motorBigMs[i] >= kSettleMs)
        {
            motorPending[i] = false;
            if (driving && ! touched && ! fromHwRecently && std::abs (v14 - motorSent14[i]) > 16)
            {
                sendToMotor (i, dch0, dcc, v14, norm, dhi, when, 'D');
                motorSent14[i] = v14;
            }
        }
        else if (driving && refresh > 0 && fader && ! touched && ! fromHwRecently && nowMs - lastSendMs[i] >= refresh)
        {
            sendToMotor (i, dch0, dcc, v14, norm, dhi, when, 'R');
            motorSent14[i] = v14;
            lastSendMs[i] = nowMs;
        }
    }

    // The firmware shows the page of the last CC it received (encoder or faders). An encoder value from
    // automation/synth/jump is updated on the device quietly: right after it we repeat the current value of one fader
    // (same motor target, it does not move), so the device screen stays on the faders.
    if (encAutoSent && driving)
        for (int f = 0; f < kNumFaders; ++f)
            if (motorSent14[f] >= 0 && ! slotTouched[f].load())
            {
                const int fcc = deviceCcFor (f);
                const bool fhi = hi14 && fcc + 32 <= 127;
                sendToMotor (f, dch0, fcc, motorSent14[f], (float) motorSent14[f] / 16383.0f, fhi, when, 'V');
                break;
            }

    // --- hosted synth ---
    const juce::SpinLock::ScopedTryLockType tl (innerLock);
    if (tl.isLocked() && inner != nullptr)
    {
        // Value N (host automation / fader / our GUI) -> synth parameter
        for (int r = 0; r < kNumRows; ++r)
            if (target[r] != nullptr)
            {
                const float v = values[r]->get();
                if (std::abs (v - pushedValue[r].load()) > 1.0e-6f) pushToSynth (r, v);
            }

        if (! daw)
        {
        inner->setPlayHead (getPlayHead());
        const int total = audio.getNumSamples();
        const int cap = innerBuffer.getNumSamples();
        const int nCh = juce::jmin (innerBuffer.getNumChannels(), juce::jmax (inner->getTotalNumInputChannels(), inner->getTotalNumOutputChannels()));
        const int outCh = juce::jmin (nCh, inner->getTotalNumOutputChannels());
        if (cap > 0 && nCh > 0)
        {
            for (int pos = 0; pos < total; pos += cap)
            {
                const int n = juce::jmin (cap, total - pos);
                juce::AudioBuffer<float> view (innerBuffer.getArrayOfWritePointers(), nCh, n);
                view.clear();
                chunkMidi.clear();
                chunkMidi.addEvents (out, pos, n, -pos);
                inner->processBlock (view, chunkMidi);
                if (outCh >= 2)
                {
                    audio.copyFrom (0, pos, view, 0, 0, n);
                    if (audio.getNumChannels() > 1) audio.copyFrom (1, pos, view, 1, 0, n);
                }
                else if (outCh == 1)
                    for (int c = 0; c < audio.getNumChannels(); ++c) audio.copyFrom (c, pos, view, 0, 0, n);
            }
        }
        }
    }

    // an instrument outputs no MIDI; as DAW instrument the (filtered) MIDI + CCs of unbound faders go on to the synth
    if (daw) midi.swapWith (out); else midi.clear();
}

//==============================================================================
// CoreMIDI thread
void LinkHostProcessor::midiFromDevice (uint8_t status, uint8_t d1, uint8_t d2)
{
    if (isolatedForTest.load()) return;
    const int type = status & 0xF0;
    const int ch0 = status & 0x0F;

    if (learnSlot.load() >= 0)
        learnFeed (status, d1, d2);

    // Touch: Note On 104 + fader, 127 = touched, 0 = released (firmware 1.5.5+, CC + Read CC)
    if ((type == 0x90 || type == 0x80) && d1 >= 0x68 && d1 < 0x68 + kNumFaders)
    {
        const bool held = (type == 0x90 && d2 > 0);
        const int f = d1 - 0x68;
        deviceSendsTouch = true;
        devCh = ch0;
        hwTouched[f] = held;
        hwTouchMs[f] = msNow();
        touchSeq[f].fetch_add (1);
        return;
    }

    if (type != 0xB0) return;
    applyDeviceCC (ch0, d1, d2);
}

void LinkHostProcessor::applyDeviceCC (int ch0, int d1, uint8_t d2)
{
    if (d1 >= 120) return;

    int touchedCount = 0, touchedFader = -1;
    for (int f = 0; f < kNumFaders; ++f)
        if (hwTouched[f].load()) { ++touchedCount; touchedFader = f; }
    if (touchedCount == 1)
    {
        const int pf = touchedFader;
        const int known = devCC[pf].load();
        const bool isOwnLsb = known >= 0 && d1 == known + 32;
        if (! isOwnLsb && known != d1)
        {
            for (int f = 0; f < kNumFaders; ++f)
                if (f != pf && devCC[f].load() == d1) devCC[f] = -1;
            if (devEncCC.load() == d1) devEncCC = -1;
            devCC[pf] = d1;
            devCh = ch0;
            devMapSeq.fetch_add (1);
        }
        else if (devCh.load() != ch0)
        {
            devCh = ch0;
            devMapSeq.fetch_add (1);
        }
    }

    if (ch0 != deviceChannel()) return;

    auto deliver = [this] (int i, int v)
    {
        rxValue14[i] = juce::jlimit (0, 16383, v);
        rxTimeMs[i] = msNow();
        rxSeq[i].fetch_add (1);
    };

    for (int i = 0; i < kNumFaders; ++i)
    {
        const int cc = deviceCcFor (i);
        if (d1 == cc)
        {
            rxMsb[i] = d2;
            if (lsbSeen[i].load()) deliver (i, (d2 << 7) | (rxValue14[i].load() & 0x7F));
            else                   deliver (i, juce::roundToInt (d2 * 16383.0 / 127.0));
            return;
        }
        if (cc + 32 <= 127 && d1 == cc + 32)
        {
            if (! lsbSeen[i].exchange (true)) devMapSeq.fetch_add (1);
            deliver (i, (rxMsb[i] << 7) | d2);
            return;
        }
    }

    bool anyTouched = false;
    for (auto& t : hwTouched) anyTouched = anyTouched || t.load();
    bool isLsbOfFader = false;
    for (int i = 0; i < kNumFaders; ++i)
        isLsbOfFader = isLsbOfFader || d1 == deviceCcFor (i) + 32;
    if (deviceSendsTouch.load() && ! anyTouched && ! isLsbOfFader && devEncCC.load() != d1)
    {
        devEncCC = d1;
        devCh = ch0;
        devMapSeq.fetch_add (1);
    }

    if (d1 == deviceCcFor (kEncSlot))
        deliver (kEncSlot, juce::roundToInt (d2 * 16383.0 / 127.0));
}

void LinkHostProcessor::learnFeed (uint8_t status, uint8_t d1, uint8_t)
{
    if ((status & 0xF0) != 0xB0 || d1 >= 120 || learnStage.load() != 0) return;
    learnCh = status & 0x0F;
    learnCc = d1;
    learnStage = 1;
}

void LinkHostProcessor::learnFinish()
{
    const int i = learnSlot.load();
    learnSlot = -1;
    if (i < 0 || i >= kNumSlots) return;
    auto& p = presets[currentPreset];
    if (i == kEncSlot) p.encCC = learnCc.load();
    else               p.faderCC[i] = learnCc.load();
    p.channel = learnCh.load();
    applyPresetFromUser();
}

// Message thread, 100 Hz: Touch/Latch gestures, device values -> Value N, synth -> Value N, panel.
void LinkHostProcessor::timerCallback()
{
    const auto nowMs = msNow();

    // the host does not call processBlock (idle track): keep the device in step from here, 50 Hz
    if (prepared && (++idleTick & 1) == 0 && nowMs - lastAudioMs.load() > 200 && processLock.tryEnter())
    {
        idleAudio.clear();
        idleMidi.clear();
        processInternal (idleAudio, idleMidi, true);
        processLock.exit();
    }

    if (learnSlot.load() >= 0 && learnStage.load() == 1)
        learnFinish();

    if (dawMode.load())
        if (auto* d = dynamic_cast<DawTrackInstrument*> (inner.get())) d->setLearning (learnRow.load() >= 0);

    // Cubase Quick Controls: the hand on fader k -> touch of Quick Control k (automation Touch / Latch)
    if (quickControls.load())
        for (int f = 0; f < kNumFaders; ++f)
            if (const bool t = hwTouched[f].load(); t != qcTouchSent[f])
            {
                qcTouchSent[f] = t;
                port->sendQuickControlTouch (f, t);
            }

    // Learn param: a synth knob moved
    if (learnRow.load() >= 0)
    {
        const int p = learnParam.exchange (-1);
        if (p >= 0)
        {
            const int r = learnRow.exchange (-1);
            if (r >= 0) bindRow (r, p);
        }
    }

    if (paramInfoDirty.exchange (false) && inner != nullptr)
        resolveTargets (false);   // synth parameter names changed

    if (latencyDirty.exchange (false) && inner != nullptr)
    {
        setLatencySamples (inner->getLatencySamples());
        innerTail = inner->getTailLengthSeconds();
    }

    const bool editing = ui.mode == ShipUi::Mode::edit;
    const bool driving = drivesDevice();
    port->pumpOwnership();

    for (int i = 0; i < kNumSlots; ++i)
    {
        auto begin = [this, i]
        {
            if (gestureActive[i]) return;
            gestureRow[i] = slotRow[i].load();
            if (! uiGesture[i] && gestureRow[i] >= 0) beginRowGesture (gestureRow[i]);
            gestureActive[i] = true;
            slotTouched[i] = true;
        };
        auto end = [this, i]
        {
            if (! gestureActive[i]) return;
            if (! uiGesture[i] && gestureRow[i] >= 0) endRowGesture (gestureRow[i]);
            gestureRow[i] = -1;
            gestureActive[i] = false;
            slotTouched[i] = false;
        };

        if (! driving)
        {
            if (i < kNumFaders) seenTouchSeq[i] = touchSeq[i].load();
            seenSeq[i] = rxSeq[i].load();
            if (gestureActive[i]) end();
            continue;
        }

        bool releasedNow = false;
        if (i < kNumFaders)
        {
            const auto tseq = touchSeq[i].load();
            if (tseq != seenTouchSeq[i])
            {
                seenTouchSeq[i] = tseq;
                if (hwTouched[i].load()) { if (! editing) begin(); }
                else                     releasedNow = true;
            }
        }

        const auto seq = rxSeq[i].load();
        if (seq != seenSeq[i])
        {
            seenSeq[i] = seq;
            const int v = rxValue14[i].load();
            if (editing && i < kNumFaders)
                ui.editFader (i, v >> 7);
            else
            {
                begin();
                echoValue14[i] = v;
                motorSent14[i] = v;   // the fader is physically there
                setSlotValueFromDevice (i, (float) v / 16383.0f);
            }
        }

        if (! gestureActive[i])
            continue;

        const bool touchDriven = deviceSendsTouch.load() && i < kNumFaders;
        if (releasedNow)
            end();
        else if (touchDriven ? ! hwTouched[i].load() && nowMs - rxTimeMs[i].load() > touchTimeoutMs.load()
                             : nowMs - rxTimeMs[i].load() > touchTimeoutMs.load())
            end();
    }

    syncFromSynth();
    if (debugEnabled() && ! isolatedForTest.load())   // the test reads the log itself
    {
        std::vector<MotorEvent> ev;
        drainMotorLog (ev);
        for (auto& e : ev)
            debugText ("MOTOR fader " + juce::String (e.slot + 1) + " v14 " + juce::String (e.v14) + " " + juce::String::charToString (e.why)
                       + " @" + juce::String (e.ms, 1));
    }
    followDevice();
    if (! followReaperSelection())
        followLogicSelection();
    if (driving) syncToDevice();
    ui.tick();
}

//==============================================================================
void LinkHostProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement root ("MidiShipLinkHost");
    root.setAttribute ("version", 1);
    root.setAttribute ("port", port->getPreferredName());
    root.setAttribute ("latencyMs", (double) latencyMs.load());
    root.setAttribute ("touchTimeoutMs", touchTimeoutMs.load());
    root.setAttribute ("refreshMs", refreshMs.load());
    root.setAttribute ("thru", thruToInstrument.load());
    root.setAttribute ("useHostTime", useHostTime.load());
    root.setAttribute ("cc14", cc14.load());
    root.setAttribute ("sendAllCC", sendAllCC.load());
    root.setAttribute ("extended", extended.load());
    root.setAttribute ("preset", currentPreset);
    root.setAttribute ("deviceIp", deviceIp);
    root.setAttribute ("followTrack", followTrack.load());
    root.setAttribute ("followSurface", followSurface.load());
    root.setAttribute ("surfaceAlias", surfaceAlias);
    root.setAttribute ("showNames", showParamNames.load());
    root.setAttribute ("synthWithEditor", openSynthWithEditor.load());
    if (synthPosValid) { root.setAttribute ("synthX", synthPos.x); root.setAttribute ("synthY", synthPos.y); }

    for (int i = 0; i < kNumPresets; ++i)
    {
        auto* e = root.createNewChildElement ("Preset");
        e->setAttribute ("index", i);
        for (int f = 0; f < kNumFaders; ++f) e->setAttribute ("cc" + juce::String (f + 1), presets[i].faderCC[f]);
        e->setAttribute ("enc", presets[i].encCC);
        e->setAttribute ("ch", presets[i].channel);
        for (int r = 0; r < kNumRows; ++r)
        {
            const auto& rr = presets[i].rows[r];
            auto* x = e->createNewChildElement ("Row");
            x->setAttribute ("index", r);
            x->setAttribute ("src", rr.source);
            if (rr.hasParam())
            {
                x->setAttribute ("id", rr.paramId);
                x->setAttribute ("param", rr.paramIndex);
                x->setAttribute ("name", rr.paramName);
            }
        }
    }
    for (int r = 0; r < kNumRows; ++r)
    {
        auto* e = root.createNewChildElement ("Value");
        e->setAttribute ("index", r);
        e->setAttribute ("v", (double) values[r]->get());
    }
    {
        const juce::ScopedLock sl (stateLock);
        if (auto e = innerToXml()) root.addChildElement (e.release());
    }
    copyXmlToBinary (root, dest);
}

void LinkHostProcessor::setStateInformation (const void* data, int size)
{
    auto root = getXmlFromBinary (data, size);
    if (root == nullptr || ! root->hasTagName ("MidiShipLinkHost")) return;

    std::shared_ptr<juce::XmlElement> xml (root.release());
    auto apply = [this, xml]
    {
        auto& r = *xml;
        // The device port, timing, follow and window options are automatic / fixed now (no menu any more):
        // values saved by older versions are ignored.
        port->setPreferredName ("MidiShip-M");
        latencyMs        = 0.0f;
        touchTimeoutMs   = 400;
        refreshMs        = 0;
        thruToInstrument = true;
        useHostTime      = true;
        cc14      = r.getBoolAttribute ("cc14", false);
        sendAllCC = r.getBoolAttribute ("sendAllCC", false);
        extended  = r.getBoolAttribute ("extended", false);
        currentPreset = juce::jlimit (0, kNumPresets - 1, r.getIntAttribute ("preset", 0));
        pushedPreset = currentPreset;
        deviceIp = {};   // the Wi-Fi copy of the assignments is gone from the menu: USB SysEx writes them
        followTrack = true;
        followSurface = true;
        surfaceAlias = r.getStringAttribute ("surfaceAlias");
        showParamNames = r.getBoolAttribute ("showNames", true);
        openSynthWithEditor = true;
        synthPosValid = r.hasAttribute ("synthX") && r.hasAttribute ("synthY");
        if (synthPosValid) synthPos = { r.getIntAttribute ("synthX"), r.getIntAttribute ("synthY") };
        port->setAlias (surfaceAlias, this);

        for (auto* e : r.getChildWithTagNameIterator ("Preset"))
        {
            const int i = e->getIntAttribute ("index", -1);
            if (i < 0 || i >= kNumPresets) continue;
            auto& p = presets[i];
            p.reset();
            for (int f = 0; f < kNumFaders; ++f)
                p.faderCC[f] = juce::jlimit (0, 127, e->getIntAttribute ("cc" + juce::String (f + 1), kDefaultFaderCC[f]));
            p.encCC   = juce::jlimit (0, 127, e->getIntAttribute ("enc", 0));
            p.channel = juce::jlimit (0, 15, e->getIntAttribute ("ch", 0));
            for (auto* x : e->getChildWithTagNameIterator ("Row"))
            {
                const int k = x->getIntAttribute ("index", -1);
                if (k < 0 || k >= kNumRows) continue;
                auto& rr = p.rows[k];
                rr.source = Preset::defaultSource (k);   // row N is always fader N / encoder
                rr.paramId = x->getStringAttribute ("id");
                rr.paramIndex = x->getIntAttribute ("param", -1);
                rr.paramName = x->getStringAttribute ("name");
            }
        }
        for (auto* e : r.getChildWithTagNameIterator ("Value"))
        {
            const int i = e->getIntAttribute ("index", -1);
            if (i >= 0 && i < kNumRows)
                values[i]->setValueNotifyingHost ((float) e->getDoubleAttribute ("v", 0.0));
        }

        // Synth: create the instance on the message thread (AU requires it), apply the state after creation
        if (auto* inst = r.getChildByName ("Instrument"))
        {
            juce::PluginDescription desc;
            if (auto* d = inst->getChildByName ("PLUGIN"); d != nullptr && desc.loadFromXml (*d))
            {
                juce::MemoryBlock mb;
                mb.fromBase64Encoding (inst->getStringAttribute ("state"));
                if (desc.pluginFormatName == DawTrackInstrument::kFormatName)   // instrument source B
                {
                    if (! dawMode.load())
                    {
                        if (canUseDawInstrument()) useDawInstrument();
                        else
                        {
                            // not REAPER (yet): keep the choice in the saved state
                            const juce::ScopedLock sl (stateLock);
                            pendingInnerXml = std::make_unique<juce::XmlElement> (*inst);
                        }
                    }
                }
                else
                {
                const bool same = inner != nullptr && inner->getPluginDescription().isDuplicateOf (desc)
                                  && inner->getPluginDescription().fileOrIdentifier == desc.fileOrIdentifier;
                if (same)
                {
                    if (mb.getSize() > 0) inner->setStateInformation (mb.getData(), (int) mb.getSize());
                }
                else
                {
                    {
                        const juce::ScopedLock sl (stateLock);
                        pendingInnerXml = std::make_unique<juce::XmlElement> (*inst);
                    }
                    loadInstrument (desc, &mb);
                }
                }
            }
        }
        else if (inner != nullptr)
            unloadInstrument();

        applyPreset (true);
        for (auto& v : lastSent14) v = -1;
    };

    if (juce::MessageManager::getInstance()->isThisTheMessageThread())
        apply();
    else
    {
        {
            // until the state is applied, getStateInformation returns it as is
            const juce::ScopedLock sl (stateLock);
            if (auto* inst = xml->getChildByName ("Instrument"))
                pendingInnerXml = std::make_unique<juce::XmlElement> (*inst);
        }
        auto flag = alive;
        juce::MessageManager::callAsync ([flag, apply] { if (*flag) apply(); });
    }
}

juce::AudioProcessorEditor* LinkHostProcessor::createEditor()
{
    return new LinkHostEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LinkHostProcessor();
}
