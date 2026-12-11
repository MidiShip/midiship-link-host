// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// MidiShip Link Host — плагин-инструмент (AU aumu / VST3 Instrument): оболочка для синтезатора.
// Внутри загружается AU- или VST3-инструмент; 4 фейдера и энкодер MidiShip-M привязываются к параметрам синта
// напрямую (без MIDI Learn в синте). Параметры хоста: Fader 1…4, Encoder.
//   фейдер MidiShip-M  -> Fader N (автоматизация хоста, Touch/Latch по нотам касания) -> параметр синта
//   параметр синта (ручка в его окне, его автоматизация, пресет) -> Value N -> CC на мотор MidiShip-M
// Связь с прибором — напрямую через CoreMIDI (MidiShipPort), т.к. Logic не даёт инструменту MIDI-выход.
// Код прибора (пресеты, OLED, follow-track, SysEx/Wi-Fi) скопирован из link-plugin и доработан.
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "MidiShipPort.h"
#include "ShipUi.h"
#include "PluginScanner.h"

static constexpr int kNumFaders  = 4;                 // FADER_COUNT
static constexpr int kEncSlot    = kNumFaders;        // слот энкодера
static constexpr int kNumSlots   = kNumFaders + 1;
static constexpr int kNumPresets = 10;                // CC_PRESET_COUNT
static constexpr int kNumRows    = kNumSlots;         // строка N = фейдер N / энкодер (Fader 1…4, Encoder)
static constexpr int kDefaultFaderCC[kNumFaders] = { 1, 11, 21, 7 };   // defaultFaderParam

// Строка маппинга: источник (фейдер/энкодер MidiShip-M или нет) -> параметр вложенного синта
struct MapRow
{
    int source = -1;              // 0..3 фейдер, 4 энкодер, -1 только GUI/автоматизация
    juce::String paramId;         // HostedAudioProcessorParameter::getParameterID()
    int paramIndex = -1;          // индекс в getParameters() (запасной ключ)
    juce::String paramName;       // имя (запасной ключ + показ, если синт не загружен)

    bool hasParam() const { return paramIndex >= 0 || paramId.isNotEmpty(); }
    void clearParam()     { paramId = {}; paramIndex = -1; paramName = {}; }
};

struct Preset
{
    int faderCC[kNumFaders] { 1, 11, 21, 7 };
    int encCC   = 0;     // 0..95 в Edit (ENC_CC_COUNT)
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
        return l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
            && (l.inputBuses.isEmpty() || l.getMainInputChannelSet().isDisabled());
    }
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "MidiShip Link Host"; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return innerTail.load(); }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==========================================================================
    // Вложенный инструмент (message thread)
    void loadInstrument (const juce::PluginDescription&, const juce::MemoryBlock* stateToRestore = nullptr);
    void unloadInstrument();
    bool hasInstrument() const                     { return inner != nullptr; }
    juce::AudioPluginInstance* getInstrument()     { return inner.get(); }
    juce::String instrumentName() const;
    juce::String loadError;                        // последняя ошибка загрузки (показ в GUI)
    bool isLoading() const                         { return loadingCount > 0; }
    void showSynthWindow();
    void closeSynthWindow();
    std::function<void()> onInstrumentChanged;     // для редактора (message thread)
    juce::SharedResourcePointer<PluginScanner> scanner;

    // Параметры синта для выбора в строках
    juce::StringArray instrumentParamNames() const;

    //==========================================================================
    // Строки маппинга текущего пресета (message thread)
    MapRow& row (int r)                            { return presets[currentPreset].rows[r]; }
    void bindRow (int r, int paramIndex);          // -1 = отвязать
    void setRowSource (int r, int source);
    juce::String rowParamText (int r) const;       // имя параметра синта (или «—»)
    juce::String rowValueText (int r) const;       // текст значения параметра синта
    juce::String slotParamName (int slot) const;   // имя привязанного параметра (пусто — не привязан)
    std::atomic<bool> showParamNames { true };     // на экране: имя параметра синта (true) или номер CC
    bool rowResolved (int r) const                 { return targetIndex[r].load() >= 0; }
    int  rowTargetIndex (int r) const              { return targetIndex[r].load(); }
    void startParamLearn (int r);
    void cancelParamLearn()                        { learnRow = -1; }
    std::atomic<int> learnRow { -1 };

    juce::AudioParameterFloat* values[kNumRows] {};   // Value 1…8 (автоматизация хоста)

    // Жесты мыши по строке в нашем GUI
    void rowBeginGesture (int r);
    void rowSetValue (int r, float norm);
    void rowEndGesture (int r);

    //==========================================================================
    // Пресеты (message thread). После изменения — applyPreset().
    Preset presets[kNumPresets];
    int    currentPreset = 0;
    void   applyPreset (bool silent = true);
    void   applyPresetFromUser (bool allPresets = false);   // + записать в MidiShip-M (SysEx / Wi-Fi)

    juce::String deviceIp;
    std::atomic<bool> deviceSysEx { false };
    juce::String deviceFirmware;
    std::shared_ptr<std::atomic<int>> httpState = std::make_shared<std::atomic<int>> (0);

    std::atomic<bool>  cc14 { false };
    std::atomic<bool>  ump32 { false };         // мотору: MIDI 2.0 UMP CC (32 бита) вместо MIDI 1.0
    std::atomic<bool>  sendAllCC { false };
    std::atomic<bool>  extended { false };

    std::atomic<float> latencyMs { 0.0f };
    std::atomic<int>   touchTimeoutMs { 400 };
    std::atomic<int>   refreshMs { 0 };
    std::atomic<bool>  thruToInstrument { true };   // CC фейдеров без привязки -> в синт как MIDI CC
    std::atomic<bool>  useHostTime { true };

    // Значение слота (фейдер/энкодер) = Value строки, привязанной к нему, иначе свободное значение
    int   rowForSlot (int slot) const               { return slotRow[slot].load(); }
    float slotNorm (int slot) const;
    int   value7 (int slot) const;
    int   value14 (int slot) const                  { return juce::roundToInt (slotNorm (slot) * 16383.0f); }

    // Движение рукой (прибор или наш GUI) — только оно переключает экран фейдеры/энкодер.
    // Автоматизация, синт, прыжок, пресет меняют значения тихо.
    std::atomic<uint32_t> userMoveSeq[kNumSlots] {};

    void requestSendAll()                           { sendAllSeq.fetch_add (1); }

    std::atomic<bool>  hwTouched[kNumFaders] {};
    std::atomic<int64_t> hwTouchMs[kNumFaders] {};

    std::atomic<bool> followTrack { true };
    bool drivesDevice() const noexcept   { return ! followTrack.load() || port->isOwner (this); }
    void claimByUser() noexcept          { if (followTrack.load()) port->claimOwner (this); }
    std::atomic<bool> followSurface { true };
    uint32_t seenSurfaceSeq = 0;
    juce::String surfaceAlias;
    bool wasOwnerMsg = false;
    void followLogicSelection();

    VST3ClientExtensions* getVST3ClientExtensions() override { return this; }
    void setIHostApplication (Steinberg::FUnknown*) override;
    void* reaperHost = nullptr;
    bool (*reaperIsTrackSelected) (void*) = nullptr;
    bool reaperWasSelected = false;
    bool followReaperSelection();
    static bool stripNameMatches (const juce::String& strip, const juce::String& track);
    std::atomic<bool>  deviceSendsTouch { false };
    std::atomic<int>   devCC[kNumFaders];
    std::atomic<int>   devEncCC { -1 };
    std::atomic<int>   devCh { -1 };
    std::atomic<float> measuredLeadMs { 0.0f };
    std::atomic<bool>  hostTimeAvailable { false };

    // Learn CC (как в Link): следующий CC задаёт CC + канал фейдера/энкодера
    void startLearn (int slot)  { learnStage = 0; learnSlot = slot; }
    void cancelLearn()          { learnSlot = -1; }
    std::atomic<int> learnSlot { -1 };

    // Жесты мыши по фейдерам/энкодеру устройства
    void uiBeginGesture (int slot);
    void uiSetValue (int slot, float norm);
    void uiEndGesture (int slot);
    bool uiGestureActive (int slot) const       { return uiGesture[slot]; }

    juce::SharedResourcePointer<MidiShipPort> port;
    ShipUi ui { *this };

    static bool debugEnabled();

    // Журнал отправок на мотор (диагностика «дрожи»): аудиопоток пишет без блокировок,
    // таймер сбрасывает в /tmp/midiship-link-host.log (если есть /tmp/midiship-link-host-debug), тест читает сам.
    // why: A — изменение Value (автоматизация/GUI/фейдер), F — обратная связь синта, I — начальная/пресет/главный,
    //      S — Send All, R — периодический повтор, D — отложенная доводка после большого скачка
    struct MotorEvent { double ms = 0; int slot = 0, v14 = 0; char why = 0; };
    void drainMotorLog (std::vector<MotorEvent>&);
    void installInstrumentForTest (std::unique_ptr<juce::AudioPluginInstance> p) { installInner (std::move (p), nullptr); }
    std::atomic<bool> isolatedForTest { false };   // тест: не слать в прибор и не слушать его (журнал MOTOR пишется)

private:
    // --- вложенный синт ---
    std::unique_ptr<juce::AudioPluginInstance> inner;   // меняется только на message thread под innerLock
    juce::SpinLock innerLock;
    std::unique_ptr<SynthWindow> synthWindow;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>> (true);
    juce::CriticalSection stateLock;                     // смена синта <-> getStateInformation
    juce::MidiBuffer chunkMidi;
    std::atomic<bool> resyncAll { false };
    int64_t lastPollMs = 0;
    int gestureRow[kNumSlots] { -1, -1, -1, -1, -1 };
    int uiGestureRow[kNumSlots] { -1, -1, -1, -1, -1 };
    juce::AudioBuffer<float> innerBuffer;
    std::atomic<double> innerTail { 0.0 };
    int loadingCount = 0;
    int loadGeneration = 0;
    std::unique_ptr<juce::XmlElement> pendingInnerXml;   // описание+state, пока синт грузится
    bool prepared = false;
    double preparedRate = 44100.0;
    int    preparedBlock = 512;
    void prepareInner (juce::AudioPluginInstance&);
    void installInner (std::unique_ptr<juce::AudioPluginInstance>, const juce::MemoryBlock* state);
    std::unique_ptr<juce::XmlElement> innerToXml();

    // параметры синта по строкам (читаются аудио-потоком под innerLock)
    juce::AudioProcessorParameter* target[kNumRows] {};
    std::atomic<int> targetIndex[kNumRows];
    std::atomic<int> slotRow[kNumSlots];
    std::atomic<float> freeValue[kNumSlots] {};          // слот без строки: значение только для CC/GUI
    void resolveTargets (bool pullValues);              // message thread

    // Value -> синт
    std::atomic<float>   pushedValue[kNumRows];          // последнее значение, отправленное в синт
    std::atomic<int64_t> pushedMs[kNumRows] {};
    std::atomic<int64_t> lastAudioMs { 0 };
    void pushToSynth (int r, float v);                   // любой поток (под innerLock у вызывающего)

    // синт -> Value (слушатель вызывается с любого потока: только атомики)
    std::atomic<float>    synthValue[kNumRows] {};
    std::atomic<uint32_t> synthSeq[kNumRows] {};
    uint32_t              seenSynthSeq[kNumRows] {};
    std::atomic<uint32_t> synthGestureSeq[kNumRows] {};
    std::atomic<bool>     synthGesture[kNumRows] {};
    uint32_t              seenSynthGestureSeq[kNumRows] {};
    bool                  rowGestureFromSynth[kNumRows] {};
    std::atomic<bool>     latencyDirty { false }, paramInfoDirty { false };
    void audioProcessorParameterChanged (juce::AudioProcessor*, int index, float value) override;
    void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override;
    void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int index) override;
    void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int index) override;
    void syncFromSynth();                                // message thread (таймер)

    // Learn param: пошевелить ручку в синте. Параметры, которые меняются сами (LFO, метры), отсеиваются.
    std::atomic<int>     learnParam { -1 };
    std::atomic<int64_t> learnStartMs { 0 };
    static constexpr int kMaxLearnParams = 8192;
    std::atomic<bool>    noisyParam[kMaxLearnParams] {};
    static constexpr int kLearnSettleMs = 300;

    // --- Value / жесты ---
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
    }
    void debugText (const juce::String&);

    struct LogSlot { std::atomic<uint32_t> seq { 0 }; MotorEvent e; };
    static constexpr uint32_t kLogSize = 4096;
    LogSlot motorLog[kLogSize];
    std::atomic<uint32_t> motorLogWrite { 0 };
    uint32_t motorLogRead = 0;
    void sendToMotor (int slot, int ch0, int cc, int v14, float norm, bool hiRes, bool u32, uint64_t when, char why) noexcept;
    std::atomic<bool> valueFromSynth[kNumRows] {};
    std::atomic<float> synthEcho[kNumRows] {};            // как синт сохранил наше последнее значение (-1 = ещё нет)
    static constexpr float kQuantTol = 0.02f;            // до 2,5 шага 7-bit: округление синтом, не движение ручки
    bool isSynthEcho (int r, float v, int64_t now) noexcept;
    int    motorSent14[kNumSlots] { -1, -1, -1, -1, -1 };  // последняя цель мотора (аудиопоток)
    double motorBigMs[kNumSlots] {};                      // когда ушла большая (> 1024 LSB) цель
    bool   motorPending[kNumSlots] {};
    bool   encHeldWhilePlaying = false;                   // энкодер не слали прибору во время Play — отправить после стопа
    static constexpr double kSettleMs = 400.0;

    juce::MidiBuffer scratch;
    double sampleRate = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LinkHostProcessor)
};
