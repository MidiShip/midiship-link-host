// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// MidiShip Link Host — direct MIDI connection to the MidiShip-M controller
// (macOS: CoreMIDI in MidiShipPort.mm; Windows: JUCE MIDI devices in MidiShipPortWin.cpp).
// One shared object per process (SharedResourcePointer): all plug-in instances
// send to the same port and receive the incoming fader CCs.
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>
#include <tuple>
#include <map>

class MidiShipPort
{
public:
    struct Listener
    {
        virtual ~Listener() = default;
        // Called from the CoreMIDI thread. status = full status byte (0xB0 | ch).
        virtual void midiFromDevice (uint8_t status, uint8_t data1, uint8_t data2) = 0;
        // Complete SysEx from the device, without F0/F7. CoreMIDI thread.
        virtual void sysexFromDevice (const uint8_t*, size_t) {}
    };

    MidiShipPort();
    ~MidiShipPort();

    // Real-time safe: no allocations or blocking. hostTime in host-time units (nowHostTime()), 0 = now.
    void sendShort (uint8_t status, uint8_t data1, uint8_t data2, uint64_t hostTime);
    void sendCC14 (int channel0, int cc, int value14, bool hiRes, uint64_t hostTime);

    // SysEx (payload without F0 / F7), sent as one MIDI 1.0 packet. Not for the audio thread.
    void sendSysEx (const uint8_t* payload, size_t size);

    // To the Cubase MIDI Remote script over "MidiShip Host Select": Quick Control k (0..4) = value 0..16383,
    // sent as pitch bend on MIDI channel k+1 (14 bit). Message thread.
    void sendQuickControl (int k, int value14);
    // fader k touched / released (Cubase automation Touch mode): Note On 104+k, channel 1, velocity 127 / 0
    void sendQuickControlTouch (int k, bool touched);
    void sendToHostScript (const uint8_t* bytes, int n);   // through the device's Host port or a virtual port
    // MidiShip-M with the Host port (firmware host-port relay): the Cubase surface uses "MidiShip-M Host"
    // (Windows: "MIDIIN2 (MidiShip-M)" / "MIDIOUT2 (MidiShip-M)"); the device passes messages between it and us.
    static bool isDeviceHostPortName (const juce::String& n)
    {
        return n.containsIgnoreCase ("MidiShip-M Host")
            || ((n.startsWithIgnoreCase ("MIDIIN2 (") || n.startsWithIgnoreCase ("MIDIOUT2 (")) && n.containsIgnoreCase ("MidiShip"));
    }
    bool hostViaDevice() const;                    // Auto (or the Host port chosen) and the device has it
    juce::String getDeviceHostPortName() const;
    // diagnostics (Info screen): what arrives on the Cubase script port
    std::atomic<int> hostRxAll { 0 }, hostRxSysEx { 0 }, hostRxScript { 0 }, hostLastSx { -1 };
    bool hostPortOpen() const;
    // "where are you?" to the Cubase script: it answers with its beacon (F0 7D 4D 53 48 01 F7). Never to the device.
    static constexpr uint8_t kHostQuery[] = { 0xF0, 0x7D, 0x4D, 0x53, 0x49, 0x01, 0xF7 };
    bool hostScriptPortFound() const;

    // Port to the Cubase MIDI Remote script: any virtual port (loopMIDI, IAC bus, Windows MIDI Services).
    // Auto: the port on which the script's beacon (F0 7D 4D 53 48 v F7, every 2 s) or its messages arrive;
    // remembered for the next start. A name = only that port. Message thread.
    juce::String getHostPortName() const;          // connected/learned port, empty = none yet
    juce::String getHostPortChoice() const;        // "" = Auto
    void setHostPortChoice (const juce::String& name);
    juce::StringArray getHostPortCandidates() const;   // input port names (not the device)
    void rescanHostPort (bool forgetLearned = false);   // forget: search again (Auto)
    static constexpr const char* kDefaultHostPort = "MidiShip Host Select";

    void addListener (Listener*);
    void removeListener (Listener*);

    // Device chosen by name substring (default "MidiShip-M"). Call from the message thread.
    void setPreferredName (const juce::String& name);
    juce::String getPreferredName() const;
    juce::StringArray getDestinationNames() const;

    bool isConnected() const noexcept       { return destination.load() != 0; }
    // Device input: 0 = not found, 1 = open, 2 = found but could not be opened (Windows: in use by the DAW)
    int getInputStatus() const noexcept     { return inputStatus.load(); }
    juce::String getConnectedName() const;
    void rescanNow() { rescan(); }
    int  getSetupError() const noexcept { return setupError; }

    std::function<void()> onDevicesChanged;   // message thread

    // "Follow selected track": which plugin instance drives MidiShip-M. Realtime-safe.
    // 0 = nobody claimed yet (every instance may send), kExternal = an instance in another process.
    static constexpr uintptr_t kExternal = 1;
    void claimOwner (const void* who) noexcept
    {
        const auto v = (uintptr_t) who;
        if (owner.exchange (v) != v) { ownerSeq.fetch_add (1); claimToPost = true; }
    }
    void releaseOwner (const void* who) noexcept   { auto v = (uintptr_t) who; owner.compare_exchange_strong (v, 0); }
    bool isOwner (const void* who) const noexcept  { const auto o = owner.load(); return o == 0 || o == (uintptr_t) who; }
    uint32_t getOwnerSeq() const noexcept          { return ownerSeq.load(); }
    void pumpOwnership();                          // message thread: tells other processes about a claim

    // Virtual Mackie Control surface "MidiShip Link Host Surface": Logic tells it which track is selected.
    // Created on first use (message thread). Selection: Note On 0x18+strip (select LED), names: LCD top row.
    void enableSurface();
    bool surfaceExists() const noexcept      { return surfaceDst != 0; }
    bool surfaceHandshake() const noexcept   { return surfaceConnected.load(); }
    uint32_t getSurfaceSeq() const noexcept  { return surfaceSeq.load(); }
    juce::String getSelectedStripName() const;
    // Cubase MIDI Remote feedback: the selected track's Quick Control k (0..3 faders, 4 encoder) changed in the host
    // (F0 7D 4D 53 51 k hi lo F7). Value 0..16383, seq bumps on every message; selectMs = time of the last selection.
    static constexpr int kFeedbackSlots = 5;
    std::atomic<int>      feedbackValue[kFeedbackSlots] { -1, -1, -1, -1, -1 };
    std::atomic<uint32_t> feedbackSeq[kFeedbackSlots] {};
    std::atomic<int64_t>  selectMs { 0 };   // "" = no selected strip in the visible bank
    bool isOwnerStrict (const void* who) const noexcept { return owner.load() == (uintptr_t) who; }

    // Learned link "Mackie strip name -> plugin instance" (Logic gives plug-ins the channel strip name,
    // Mackie shows the track name; they may differ). Message thread.
    void setAlias (const juce::String& name, const void* who)
    {
        std::lock_guard<std::mutex> g (lock);
        for (auto it = aliases.begin(); it != aliases.end();)
            it = (it->second == (uintptr_t) who || it->first == name) ? aliases.erase (it) : std::next (it);
        if (name.isNotEmpty()) aliases[name] = (uintptr_t) who;
    }
    void setTrackName (const void* who, const juce::String& name)
    {
        std::lock_guard<std::mutex> g (lock);
        if (name.isEmpty()) trackNames.erase ((uintptr_t) who); else trackNames[(uintptr_t) who] = name;
    }
    void setTrackColour (const void* who, int rgb)      // -1 = unknown
    {
        std::lock_guard<std::mutex> g (lock);
        if (rgb < 0) trackColours.erase ((uintptr_t) who); else trackColours[(uintptr_t) who] = rgb;
    }
    // All instances with their track name and colour (-1 = unknown)
    std::vector<std::tuple<uintptr_t, juce::String, int>> getTracks() const
    {
        std::lock_guard<std::mutex> g (lock);
        std::vector<std::tuple<uintptr_t, juce::String, int>> v;
        for (auto& kv : trackNames)
        {
            const auto c = trackColours.find (kv.first);
            v.emplace_back (kv.first, kv.second, c != trackColours.end() ? c->second : -1);
        }
        return v;
    }
    bool isFullNameSelection() const { return haveFullName.load(); }   // Cubase script: exact names
    int getSelectedColour() const { return selectedColour.load(); }   // from the Cubase script, -1 = unknown
    juce::StringArray getTrackNames() const
    {
        std::lock_guard<std::mutex> g (lock);
        juce::StringArray a;
        for (auto& kv : trackNames) a.add (kv.second);
        return a;
    }
    uintptr_t aliasOwner (const juce::String& name) const
    {
        std::lock_guard<std::mutex> g (lock);
        auto it = aliases.find (name);
        return it == aliases.end() ? 0 : it->second;
    }

    // Time
    static uint64_t nowHostTime() noexcept;
    static uint64_t nanosToHostTime (uint64_t ns) noexcept;
    static int64_t  hostTimeToNanos (int64_t ht) noexcept;

private:
    void rescan();                           // message thread
    void handlePacketWords (const uint32_t* words, uint32_t count);

    uint32_t client = 0, outPort = 0, inPort = 0;
    std::atomic<uint32_t> destination { 0 };
    std::atomic<int> inputStatus { 0 };
    juce::String hostChoice, hostLearned;          // guarded by lock
   #if JUCE_MAC && ! MSH_PORTABLE_MIDI
    std::atomic<uint32_t> selectFrom { 0 }, lastScriptSource { 0 }, hostOnlySource { 0 }, hostDest { 0 };
    uint32_t learnedSource = 0;
    void pumpHostPort();
   #endif
    void loadHostPortSettings();
    void saveHostPortSettings();
    bool isScriptSysEx (const uint8_t* d, size_t n) const noexcept
    {
        return n >= 4 && d[0] == 0x7D && d[1] == 0x4D && d[2] == 0x53 && (d[3] == 0x48 || d[3] == 0x50 || d[3] == 0x51);
    }
    uint32_t connectedSource = 0;
    int setupError = 0;   // OSStatus of creating the CoreMIDI client/ports (0 = ok)

    mutable std::mutex lock;                 // names, listener list
    juce::String preferredName { "MidiShip-M" };
    juce::String connectedName;
    std::vector<Listener*> listeners;
    std::vector<uint8_t>   sysexIn;          // CoreMIDI thread: SysEx being assembled

    std::atomic<uintptr_t> owner { 0 };
    std::atomic<uint32_t>  ownerSeq { 0 };
    std::atomic<bool>      claimToPost { false };
    int notifyListenToken = -1, notifyPostToken = -1;   // Darwin notify: claims across processes and bundles
    uint64_t selfToken = 0;                              // this port object (one per MidiShip plug-in)

    void handleSurfaceWords (const uint32_t* words, uint32_t count);   // CoreMIDI thread
    void handleSelectWords (const uint32_t* words, uint32_t count);    // CoreMIDI thread: "MidiShip Select" bus
    uint32_t selectPort = 0, selectSource = 0;
    std::vector<uint32_t> selectSources;            // every other source: the select SysEx is recognised anywhere
    std::vector<uint8_t> selectSx;
    juce::String selectedFullName;                  // from the Cubase MIDI Remote script (full track name)
    std::atomic<bool> haveFullName { false };
    void surfaceSysEx();
    void surfaceSend (std::initializer_list<uint8_t> payload);
    uint32_t surfaceSrc = 0, surfaceDst = 0;
    std::vector<uint8_t> surfaceSx;
    char lcdTop[56] {};
    std::atomic<int> selectedStrip { -1 };
    std::atomic<uint32_t> surfaceSeq { 0 };
    std::atomic<bool> surfaceConnected { false };
    std::map<juce::String, uintptr_t> aliases;
    std::map<uintptr_t, juce::String> trackNames;
    std::map<uintptr_t, int> trackColours;
    std::atomic<int> selectedColour { -1 };

   #if ! JUCE_MAC || MSH_PORTABLE_MIDI
    struct WinImpl;                          // Windows: devices, sender thread, owner file
    std::unique_ptr<WinImpl> win;
   #endif
    void handleSelectSysEx (const uint8_t* d, size_t n);   // the script's SysEx without F0/F7
    bool handleDeviceScriptSysEx (const uint8_t* d, size_t n);   // from the device (Host port relay): true = used
    void sendToHostScriptPort (const uint8_t* bytes, int n);    // over the virtual port
    juce::String deviceHostName;             // guarded by lock; empty = the device has no Host port

    juce::WeakReference<MidiShipPort> selfRef;

    JUCE_DECLARE_WEAK_REFERENCEABLE (MidiShipPort)
    JUCE_DECLARE_NON_COPYABLE (MidiShipPort)
};
