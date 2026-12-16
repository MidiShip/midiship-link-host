// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// MidiShip Link Host — instrument plug-in (AU aumu / VST3 Instrument): a wrapper for a synthesizer.
// It hosts an AU or VST3 instrument; the 4 faders and encoder of MidiShip-M bind to synth parameters
// directly (no MIDI Learn in the synth). Host parameters: Fader 1…4, Encoder.
//   MidiShip-M fader -> Fader N (host automation, Touch/Latch via touch notes) -> synth parameter
//   synth parameter (knob in its window, its automation, preset) -> Value N -> CC to the MidiShip-M motor
// The device is reached directly via CoreMIDI (MidiShipPort), because Logic gives instruments no MIDI output.
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "MidiShipPort.h"
#include "ShipUi.h"
#include "PluginScanner.h"

static constexpr int kNumFaders  = 4;                 // FADER_COUNT
static constexpr int kEncSlot    = kNumFaders;        // encoder slot
static constexpr int kNumSlots   = kNumFaders + 1;
static constexpr int kNumPresets = 10;                // CC_PRESET_COUNT
static constexpr int kNumRows    = kNumSlots;         // row N = fader N / encoder (Fader 1…4, Encoder)
static constexpr int kDefaultFaderCC[kNumFaders] = { 1, 11, 21, 7 };   // defaultFaderParam

// Mapping row: source (MidiShip-M fader/encoder or none) -> hosted synth parameter
struct MapRow
{
    int source = -1;              // 0..3 fader, 4 encoder, -1 GUI/automation only
    juce::String paramId;         // HostedAudioProcessorParameter::getParameterID()
    int paramIndex = -1;          // index in getParameters() (fallback key)
    juce::String paramName;       // name (fallback key + display when the synth is not loaded)

    bool hasParam() const { return paramIndex >= 0 || paramId.isNotEmpty(); }
    void clearParam()     { paramId = {}; paramIndex = -1; paramName = {}; }
};

struct Preset
{
    int faderCC[kNumFaders] { 1, 11, 21, 7 };
    int encCC   = 0;     // 0..95 in Edit (ENC_CC_COUNT)
    int channel = 0;     // 0..15
    MapRow rows[kNumRows];

    static int defaultSource (int row) { return row; }
    void reset()
    {
        for (int i = 0; i < kNumFaders; ++i) faderCC[i] = kDefaultFaderCC[i];
        encCC = 0; channel = 0;
        for (int r = 0; r < kNumRows; ++r) { rows[r] = {}; rows[r].source = defaultSource (r); }
    }
    Preset() { reset(); }
};

class SynthWindow;

class LinkHostProcessor : public juce::AudioProcessor,
                          public juce::VST3ClientExtensions,
                          private MidiShipPort::Listener,
                          private juce::AudioProcessorListener,
                          private juce::Timer
{
public:
    LinkHostProcessor();
    ~LinkHostProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void setNonRealtime (bool isNonRealtime) noexcept override;
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        if (kMidiFxBuild) return l.inputBuses.isEmpty() && l.outputBuses.isEmpty();
        return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
            && (l.inputBuses.isEmpty() || l.getMainInputChannelSet().isDisabled());
    }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "MidiShip Link Host"; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return kMidiFxBuild; }
    bool isMidiEffect() const override { return kMidiFxBuild; }
    // "MidiShip Link Host (MIDI FX)" (Logic MIDI FX slot, AU aumi): same code, nothing hosted,
    // the faders/encoder go out as (14-bit) CCs into the instrument's MIDI stream.
   #if MSH_MIDI_FX
    static constexpr bool kMidiFxBuild = true;
   #else
    static constexpr bool kMidiFxBuild = false;
   #endif
    bool passesThrough() const noexcept            { return kMidiFxBuild || dawMode.load(); }
    double getTailLengthSeconds() const override { return innerTail.load(); }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==========================================================================
    // Hosted instrument (message thread)
    void loadInstrument (const juce::PluginDescription&, const juce::MemoryBlock* stateToRestore = nullptr,
                         bool showWindowWhenLoaded = false);
    void unloadInstrument();
    bool hasInstrument() const                     { return inner != nullptr; }
    juce::AudioPluginInstance* getInstrument()     { return inner.get(); }

    // Instrument source B, "DAW instrument": nothing hosted, the faders drive the other plug-ins on this track
    // through the DAW (REAPER). See DawInstrument.h.
    bool canUseDawInstrument();                    // message thread
    void useDawInstrument();                       // message thread
    bool isDawInstrument() const noexcept          { return dawMode.load(); }
    std::atomic<bool> dawMode { false };
    std::atomic<bool> quickControls { false };
    bool qcTouchSent[kNumFaders] {};
    bool motorDue[kNumSlots] {};   // a motor target held back while the fader was busy (touched / just moved by hand)
    void deviceFaderForTest (int slot, int v7) { applyDeviceCC (deviceChannel(), deviceCcFor (slot), (uint8_t) v7); }
    int deviceChannelForTest() const { return deviceChannel(); }
    int deviceCcForTest (int slot) const { return deviceCcFor (slot); }
    void deviceMidiForTest (uint8_t st, uint8_t d1, uint8_t d2)   // as from the device, also when isolated
    {
        const bool iso = isolatedForTest.exchange (false);
        midiFromDevice (st, d1, d2);
        isolatedForTest = iso;
    }
     // DAW instrument via Cubase Quick Controls (always drives the device)
    bool hostIsCubase() const;
    bool cubaseForTest = false;
    juce::String instrumentName() const;
    juce::String loadError;                        // last load error (shown in the GUI)
    bool isLoading() const                         { return loadingCount > 0; }
    void showSynthWindow();
    void closeSynthWindow();
    // Our editor opened/closed (message thread): with openSynthWithEditor the synth window follows it.
    void editorOpened();
    void editorClosed();
    std::atomic<bool> openSynthWithEditor { true };
    std::function<void()> onInstrumentChanged;     // for the editor (message thread)
    juce::SharedResourcePointer<PluginScanner> scanner;

    // Synth parameters to choose from
    juce::StringArray instrumentParamNames() const;

    //==========================================================================
    // Mapping rows of the current preset (message thread)
    MapRow& row (int r)                            { return presets[currentPreset].rows[r]; }
    void bindRow (int r, int paramIndex);          // -1 = unbind
    void setRowSource (int r, int source);
    juce::String rowParamText (int r) const;       // synth parameter name (or "—")
    juce::String rowValueText (int r) const;       // synth parameter value text
    juce::String slotParamName (int slot) const;   // bound parameter name (empty = not bound)
    std::atomic<bool> showParamNames { true };     // on screen: synth parameter name (true) or CC number
    bool rowResolved (int r) const                 { return targetIndex[r].load() >= 0; }
    int  rowTargetIndex (int r) const              { return targetIndex[r].load(); }
    void startParamLearn (int r);
    void cancelParamLearn()                        { learnRow = -1; }
    std::atomic<int> learnRow { -1 };

    juce::AudioParameterFloat* values[kNumRows] {};   // Fader 1…4, Encoder (host automation)

    // Mouse gestures on a row in our GUI
    void rowBeginGesture (int r);
    void rowSetValue (int r, float norm);
    void rowEndGesture (int r);

    //==========================================================================
    // Presets (message thread). After a change call applyPreset().
    Preset presets[kNumPresets];
    int    currentPreset = 0;
    void   applyPreset (bool silent = true);
    void   applyPresetFromUser (bool allPresets = false);   // + write to MidiShip-M (SysEx / Wi-Fi)

    juce::String deviceIp;
    std::atomic<bool> deviceSysEx { false };
    juce::String deviceFirmware;
    std::shared_ptr<std::atomic<int>> httpState = std::make_shared<std::atomic<int>> (0);

    std::atomic<bool>  cc14 { false };
    std::atomic<bool>  sendAllCC { false };
    std::atomic<bool>  extended { false };

    std::atomic<float> latencyMs { 0.0f };
    std::atomic<int>   touchTimeoutMs { 400 };
    std::atomic<int>   refreshMs { 0 };
    std::atomic<bool>  thruToInstrument { true };   // CCs of unbound faders -> to the synth as MIDI CC
    std::atomic<bool>  useHostTime { true };

    // Slot value (fader/encoder) = Value of the row bound to it, else a free value
    int   rowForSlot (int slot) const               { return slotRow[slot].load(); }
    float slotNorm (int slot) const;
    int   value7 (int slot) const;
    int   value14 (int slot) const                  { return juce::roundToInt (slotNorm (slot) * 16383.0f); }

    // A hand move (device or our GUI) is the only thing that switches the screen faders/encoder.
    // Automation, the synth, a jump or a preset change values quietly.
    std::atomic<uint32_t> userMoveSeq[kNumSlots] {};

    void requestSendAll()                           { sendAllSeq.fetch_add (1); }

    std::atomic<bool>  hwTouched[kNumFaders] {};
    std::atomic<int64_t> hwTouchMs[kNumFaders] {};

    std::atomic<bool> followTrack { true };
    bool drivesDevice() const noexcept   { return ! followTrack.load() || quickControls.load() || port->isOwner (this); }
    void claimByUser() noexcept          { if (followTrack.load()) port->claimOwner (this); }
    std::atomic<bool> followSurface { true };
    // AU in REAPER: REAPER gives its API (IsTrackSelected) to VST3 only, so this instance cannot follow the selected track
    juce::String getTrackNameForUi() const { return trackName; }
    bool reaperWithoutTrackInfo() const { return reaperHost == nullptr && wrapperType == wrapperType_AudioUnit && juce::PluginHostType().isReaper(); }
    uint32_t seenSurfaceSeq = 0;
    juce::String surfaceAlias;
    bool wasOwnerMsg = false;
    void followLogicSelection();

    VST3ClientExtensions* getVST3ClientExtensions() override { return this; }
    void setIHostApplication (Steinberg::FUnknown*) override;
    void* reaperHost = nullptr;
    bool makeReaperFxApi (struct ReaperFxApi&);   // ReaperHost.cpp
    std::shared_ptr<struct ReaperFxApi> dawApiForTest;   // tests: a stub REAPER instead of the real one
    bool (*reaperIsTrackSelected) (void*) = nullptr;
    bool reaperWasSelected = false;
    bool followReaperSelection();
    static juce::String normName (const juce::String&);
    static bool stripNameMatches (const juce::String& strip, const juce::String& track);
    std::atomic<bool>  deviceSendsTouch { false };
    std::atomic<int>   devCC[kNumFaders];
    std::atomic<int>   devEncCC { -1 };
    std::atomic<int>   devCh { -1 };
    std::atomic<float> measuredLeadMs { 0.0f };
    std::atomic<bool>  hostTimeAvailable { false };

    // Learn CC: the next CC sets the CC + channel of a fader/the encoder
    void startLearn (int slot)  { learnStage = 0; learnSlot = slot; }
    void cancelLearn()          { learnSlot = -1; }
    std::atomic<int> learnSlot { -1 };

    // Mouse gestures on the device faders/encoder
    void uiBeginGesture (int slot);
    void uiSetValue (int slot, float norm);
    void uiEndGesture (int slot);
    bool uiGestureActive (int slot) const       { return uiGesture[slot]; }

    juce::SharedResourcePointer<MidiShipPort> port;
    ShipUi ui { *this };

    static bool debugEnabled();

    // Log of motor sends (diagnosing jitter): the audio thread writes lock-free,
    // in a debug build the timer flushes it to the log; the test reads it itself.
    // why: A Value change (automation/GUI/fader), F synth feedback, I initial/preset/owner,
    //      S Send All, R periodic resend, D deferred settle after a big jump
    struct MotorEvent { double ms = 0; int slot = 0, v14 = 0; char why = 0; };
    void drainMotorLog (std::vector<MotorEvent>&);
    void installInstrumentForTest (std::unique_ptr<juce::AudioPluginInstance> p) { installInner (std::move (p), nullptr); }
    std::atomic<bool> isolatedForTest { false };   // test: do not send to or listen to the device (the MOTOR log is still written)

private:
    // --- hosted synth ---
    std::unique_ptr<juce::AudioPluginInstance> inner;   // changed only on the message thread under innerLock
    juce::SpinLock innerLock;
    // Hosts that stop calling processBlock for an idle track (REAPER: track not armed, transport stopped) would
    // leave the motors where they are when that track becomes the selected one. The timer then runs the device
    // part of processBlock itself (no audio, no play head); processLock keeps it apart from the audio thread.
    juce::SpinLock processLock;
    juce::AudioBuffer<float> idleAudio { 2, 32 };
    juce::MidiBuffer idleMidi;
    int idleTick = 0;
    void processInternal (juce::AudioBuffer<float>&, juce::MidiBuffer&, bool idle);
    std::unique_ptr<SynthWindow> synthWindow;
    int  editorsOpen = 0;                                // message thread
    bool synthPosValid = false;                          // last synth window position (per instance, saved in state)
    juce::Point<int> synthPos;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    juce::CriticalSection stateLock;                     // synth change <-> getStateInformation
    juce::MidiBuffer chunkMidi;
    std::atomic<bool> resyncAll { false };
    int64_t lastPollMs = 0;
    int gestureRow[kNumSlots] { -1, -1, -1, -1, -1 };
    int uiGestureRow[kNumSlots] { -1, -1, -1, -1, -1 };
    juce::AudioBuffer<float> innerBuffer;
    std::atomic<double> innerTail { 0.0 };
    int loadingCount = 0;
    int loadGeneration = 0;
    std::unique_ptr<juce::XmlElement> pendingInnerXml;   // description + state while the synth is loading
    bool prepared = false;
    double preparedRate = 44100.0;
    int    preparedBlock = 512;
    void prepareInner (juce::AudioPluginInstance&);
    void installInner (std::unique_ptr<juce::AudioPluginInstance>, const juce::MemoryBlock* state);
    std::unique_ptr<juce::XmlElement> innerToXml();

    // synth parameters per row (read by the audio thread under innerLock)
    juce::AudioProcessorParameter* target[kNumRows] {};
    std::atomic<int> targetIndex[kNumRows];
    std::atomic<int> slotRow[kNumSlots];
    std::atomic<float> freeValue[kNumSlots] {};          // slot without a row: value only for CC/GUI
    void resolveTargets (bool pullValues);              // message thread

    // Value -> synth
    std::atomic<float>   pushedValue[kNumRows];          // last value sent to the synth
    std::atomic<int64_t> pushedMs[kNumRows] {};
    std::atomic<int64_t> lastAudioMs { 0 };
    void pushToSynth (int r, float v);                   // any thread (caller holds innerLock)

    // synth -> Value (the listener is called from any thread: atomics only)
    std::atomic<float>    synthValue[kNumRows] {};
    std::atomic<uint32_t> synthSeq[kNumRows] {};
    uint32_t              seenSynthSeq[kNumRows] {};
    std::atomic<uint32_t> synthGestureSeq[kNumRows] {};
    std::atomic<bool>     synthGesture[kNumRows] {};
    uint32_t              seenSynthGestureSeq[kNumRows] {};
    bool                  rowGestureFromSynth[kNumRows] {};
    std::atomic<bool>     latencyDirty { false }, paramInfoDirty { false };
    void audioProcessorParameterChanged (juce::AudioProcessor*, int index, float value) override;
    void audioProcessorChanged (juce::AudioProcessor*, const juce::AudioProcessorListener::ChangeDetails&) override;
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int index) override;
    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int index) override;
    void syncFromSynth();                                // message thread (timer)

    // Learn param: move a knob in the synth. Parameters that change by themselves (LFO, meters) are filtered out.
    std::atomic<int>     learnParam { -1 };
    std::atomic<int64_t> learnStartMs { 0 };
    static constexpr int kMaxLearnParams = 8192;
    std::atomic<bool>    noisyParam[kMaxLearnParams] {};
    static constexpr int kLearnSettleMs = 300;

    // --- Value / gestures ---
    int  rowGestureDepth[kNumRows] {};
    void beginRowGesture (int r);
    void endRowGesture (int r);
    void setSlotValueFromDevice (int slot, float norm);   // message thread

    void midiFromDevice (uint8_t status, uint8_t d1, uint8_t d2) override;
    void sysexFromDevice (const uint8_t*, size_t) override;
    void sendDeviceCommand (std::initializer_list<uint8_t> cmdAndArgs);
    void syncToDevice();
    void pushHttp (uint16_t presetMask);
    uint16_t dirtyPresets = 0;
    int      pushedPreset = 0;
    juce::uint32 lastUserEditMs = 0;
    bool     wasConnected = false;
    std::mutex dumpLock;
    std::vector<uint8_t> pendingDump, pendingIdentity;
    std::atomic<bool> dumpReady { false }, identityReady { false };
    void applyDeviceCC (int ch0, int ccNum, uint8_t d7);
    void learnFeed (uint8_t status, uint8_t d1, uint8_t d2);
    void learnFinish();
    void timerCallback() override;

    int  deviceCcFor (int slot) const;
    void followDevice();
    std::atomic<uint32_t> devMapSeq { 0 };
    uint32_t seenDevMapSeq = 0;
    int  deviceChannel() const;

    std::atomic<int>      activeCC[kNumSlots];
    std::atomic<int>      activeCh { 0 };
    std::atomic<uint32_t> presetSeq { 0 }, sendAllSeq { 0 };
    uint32_t              seenPresetSeq = 0, seenSendAllSeq = 0;

    std::atomic<int>      learnStage { 0 }, learnCh { 0 }, learnCc { 0 };

    std::atomic<bool>     lsbSeen[kNumFaders] {};
    std::atomic<int>      rxValue14[kNumSlots] {};
    std::atomic<uint32_t> rxSeq[kNumSlots] {};
    std::atomic<int64_t>  rxTimeMs[kNumSlots] {};
    std::atomic<uint32_t> touchSeq[kNumFaders] {};
    uint32_t seenTouchSeq[kNumFaders] {};
    uint32_t seenOwnerSeqAudio = 0;
    bool     wasDriving = true;
    uint8_t  rxMsb[kNumSlots] {};
    uint32_t seenSeq[kNumSlots] {};
    bool     gestureActive[kNumSlots] {};
    std::atomic<bool> slotTouched[kNumSlots] {};
    bool     uiGesture[kNumSlots] {};
    bool     rowUiGesture[kNumRows] {};

    int      lastSent14[kNumSlots];
    double   lastSendMs[kNumSlots] {};
    std::atomic<int> echoValue14[kNumSlots];

    static constexpr double kHwQuietMs = 300.0;

    int      instanceId = 0;
    juce::String trackName;
    void updateTrackProperties (const TrackProperties& p) override
    {
        trackName = p.name.value_or (juce::String());
        port->setTrackName (this, trackName);
        port->setTrackColour (this, p.colourARGB.has_value() ? (int) (*p.colourARGB & 0xFFFFFF) : -1);
    }
    void debugText (const juce::String&);

    struct LogSlot { std::atomic<uint32_t> seq { 0 }; MotorEvent e; };
    static constexpr uint32_t kLogSize = 4096;
    LogSlot motorLog[kLogSize];
    std::atomic<uint32_t> motorLogWrite { 0 };
    uint32_t motorLogRead = 0;
    void sendToMotor (int slot, int ch0, int cc, int v14, float norm, bool hiRes, uint64_t when, char why) noexcept;
    std::atomic<bool> valueFromSynth[kNumRows] {};
    std::atomic<float> synthEcho[kNumRows] {};            // how the synth stored our last value (-1 = not yet)
    static constexpr float kQuantTol = 0.02f;            // up to 2.5 steps of 7-bit: synth rounding, not a knob move
    bool isSynthEcho (int r, float v, int64_t now) noexcept;
    int    motorSent14[kNumSlots] { -1, -1, -1, -1, -1 };  // last motor target (audio thread)
    double motorBigMs[kNumSlots] {};                      // when a big (> 1024 LSB) target was sent
    bool   motorPending[kNumSlots] {};
    bool   encHeldWhilePlaying = false;                   // encoder was not sent to the device during Play: send it after stop
    static constexpr double kSettleMs = 400.0;

    juce::MidiBuffer scratch;
    double sampleRate = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LinkHostProcessor)
};
