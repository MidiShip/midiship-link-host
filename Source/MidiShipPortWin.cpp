// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
// MidiShipPort for Windows (and any non-Apple platform): JUCE MidiInput / MidiOutput.
//  * The device is found by name ("MidiShip-M"), reopened when devices change (hot-plug).
//  * Sending from the audio thread is lock-free: messages go into a FIFO with their time stamp,
//    a sender thread delivers them at that time (Windows MIDI APIs have no scheduled send).
//  * Cubase MIDI Remote script: loopMIDI / Windows MIDI Services port "MidiShip Host Select".
//  * Owner arbitration between processes: a small file in %TEMP%.
//  * No Mackie surface (Logic does not exist on Windows).
#include "MidiShipPort.h"
#include <algorithm>
#include <array>
#include <functional>
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <mmsystem.h>
 #pragma comment (lib, "winmm.lib")
#endif

#if ! JUCE_MAC || MSH_PORTABLE_MIDI   // MSH_PORTABLE_MIDI: build this on macOS too (CI / testing)

namespace
{
    constexpr const char* kSelectPortName = "MidiShip Host Select";

    juce::File ownerFile()
    {
        return juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("midiship-link-host-owner.txt");
    }
}

#if JUCE_WINDOWS
//==============================================================================
// The Cubase script port, read with WinMM directly. Through JUCE's MidiInput (UMP layer) the script's
// SysEx did not arrive from loopMIDI on Windows while loopMIDI showed the data passing; this reader
// has its own, larger SysEx buffers and reassembles SysEx split over several buffers.
struct RawHostInput
{
    std::function<void (const uint8_t*, size_t, bool sysex)> onMessage;

    ~RawHostInput() { close(); }

    bool isOpen() const noexcept { return handle != nullptr; }

    static int findDevice (const juce::String& name)
    {
        const auto n = (int) midiInGetNumDevs();
        for (int pass = 0; pass < 2; ++pass)
            for (int i = 0; i < n; ++i)
            {
                MIDIINCAPSW caps {};
                if (midiInGetDevCapsW ((UINT) i, &caps, sizeof (caps)) != MMSYSERR_NOERROR) continue;
                const juce::String cn (caps.szPname);
                // WinMM names are cut at 31 characters
                if (pass == 0 ? cn == name : (cn.isNotEmpty() && name.startsWith (cn))) return i;
            }
        return -1;
    }

    bool open (const juce::String& name)
    {
        close();
        const int idx = findDevice (name);
        if (idx < 0) return false;
        HMIDIIN h = nullptr;
        if (midiInOpen (&h, (UINT) idx, (DWORD_PTR) &callback, (DWORD_PTR) this, CALLBACK_FUNCTION) != MMSYSERR_NOERROR)
            return false;
        handle = h;
        for (size_t k = 0; k < kBuffers; ++k)
        {
            auto& hd = headers[k];
            hd = {};
            hd.lpData = buffers[k].data();
            hd.dwBufferLength = (DWORD) buffers[k].size();
            midiInPrepareHeader (h, &hd, sizeof (hd));
            midiInAddBuffer (h, &hd, sizeof (hd));
        }
        running = true;
        if (midiInStart (h) != MMSYSERR_NOERROR) { close(); return false; }
        return true;
    }

    void close()
    {
        if (handle == nullptr) return;
        running = false;
        auto h = handle;
        midiInStop (h);
        midiInReset (h);   // returns all buffers (MIM_LONGDATA with 0 bytes)
        for (auto& hd : headers)
            for (int c = 0; c < 10 && midiInUnprepareHeader (h, &hd, sizeof (hd)) == MIDIERR_STILLPLAYING; ++c) Sleep (10);
        for (int c = 0; c < 5 && midiInClose (h) != MMSYSERR_NOERROR; ++c) Sleep (20);
        handle = nullptr;
        sysex.clear();
    }

private:
    static constexpr size_t kBuffers = 16;
    HMIDIIN handle = nullptr;
    std::atomic<bool> running { false };
    std::array<MIDIHDR, kBuffers> headers {};
    std::array<std::array<char, 1024>, kBuffers> buffers {};
    std::vector<uint8_t> sysex;   // WinMM callback thread only

    void longData (MIDIHDR* hd)
    {
        const auto* b = reinterpret_cast<const uint8_t*> (hd->lpData);
        for (DWORD k = 0; k < hd->dwBytesRecorded; ++k)
        {
            const uint8_t c = b[k];
            if (c == 0xF0) { sysex.clear(); continue; }
            if (c == 0xF7)
            {
                if (! sysex.empty() && onMessage) onMessage (sysex.data(), sysex.size(), true);   // without F0 / F7
                sysex.clear();
                continue;
            }
            if (sysex.size() < 4096) sysex.push_back (c);
        }
        if (running && handle != nullptr) midiInAddBuffer (handle, hd, sizeof (*hd));
    }

    static void CALLBACK callback (HMIDIIN, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR)
    {
        auto* self = reinterpret_cast<RawHostInput*> (inst);
        if (self == nullptr) return;
        if (msg == MIM_DATA)
        {
            const uint8_t b[3] = { (uint8_t) (p1 & 0xFF), (uint8_t) ((p1 >> 8) & 0xFF), (uint8_t) ((p1 >> 16) & 0xFF) };
            if (b[0] >= 0x80 && b[0] < 0xF0 && self->onMessage) self->onMessage (b, 3, false);
        }
        else if (msg == MIM_LONGDATA || msg == MIM_LONGERROR)
            self->longData (reinterpret_cast<MIDIHDR*> (p1));
    }
};
#endif

//==============================================================================
struct MidiShipPort::WinImpl : private juce::Thread, private juce::MidiInputCallback
{
    explicit WinImpl (MidiShipPort& p) : juce::Thread ("MidiShip-M MIDI out"), port (p)
    {
       #if JUCE_WINDOWS
        rawSel.onMessage = [this] (const uint8_t* d, size_t n, bool sx) { hostMessage (d, n, sx); };
       #endif
        startThread (juce::Thread::Priority::high);
    }

    ~WinImpl() override
    {
        signalThreadShouldExit();
        wake.signal();
        stopThread (2000);
        const juce::ScopedLock sl (devLock);
        if (in != nullptr)    in->stop();
        if (selIn != nullptr) selIn->stop();
       #if JUCE_WINDOWS
        rawSel.close();
       #endif
        closeProbes();
        in.reset(); selIn.reset(); out.reset(); selOut.reset();
    }

    // --- audio thread side: lock-free-ish FIFO (short spin lock between producers) ---
    struct Msg { uint64_t when; uint8_t n; uint8_t b[6]; };
    static constexpr int kFifoSize = 2048;
    juce::AbstractFifo fifo { kFifoSize };
    Msg ring[kFifoSize];
    juce::SpinLock pushLock;
    juce::WaitableEvent wake;

    void push (const uint8_t* b, uint8_t n, uint64_t when) noexcept
    {
        {
            const juce::SpinLock::ScopedLockType sl (pushLock);
            const auto w = fifo.write (1);
            if (w.blockSize1 + w.blockSize2 == 0) return;   // full: drop
            auto& m = ring[w.blockSize1 > 0 ? w.startIndex1 : w.startIndex2];
            m.when = when; m.n = n;
            for (int i = 0; i < n; ++i) m.b[i] = b[i];
        }
        wake.signal();
    }

    // --- SysEx (message thread) ---
    std::mutex sxLock;
    std::vector<std::vector<uint8_t>> sxQueue;

    void pushSysEx (const uint8_t* payload, size_t size)
    {
        {
            std::lock_guard<std::mutex> g (sxLock);
            sxQueue.emplace_back (payload, payload + size);
        }
        wake.signal();
    }

    // --- sender thread ---
    void run() override
    {
        while (! threadShouldExit())
        {
            wake.wait (1);
            std::vector<std::vector<uint8_t>> sx;
            {
                std::lock_guard<std::mutex> g (sxLock);
                sx.swap (sxQueue);
            }
            const juce::ScopedLock sl (devLock);
            for (auto& p : sx)
                if (out != nullptr) out->sendMessageNow (juce::MidiMessage::createSysExMessage (p.data(), (int) p.size()));

            while (fifo.getNumReady() > 0)
            {
                const auto r = fifo.read (1);
                const auto& m = ring[r.blockSize1 > 0 ? r.startIndex1 : r.startIndex2];
                if (m.when != 0)
                {
                    // hold until its time (at most 100 ms: a bad time stamp must not stall the queue)
                    const auto now = MidiShipPort::nowHostTime();
                    if (m.when > now)
                    {
                        const auto waitMs = juce::jmin<int64_t> (100, (int64_t) ((m.when - now) / 1000000));
                        if (waitMs > 0) juce::Thread::sleep ((int) waitMs);
                    }
                }
                if (out != nullptr) out->sendMessageNow (juce::MidiMessage (m.b, m.n));
            }
        }
    }

    // --- input ---
    void handleIncomingMidiMessage (juce::MidiInput* source, const juce::MidiMessage& msg) override
    {
        if (source != in.get())   // Cubase script port, or a port being probed for the script's beacon
        {
            if (source == selIn.get())
            {
                if (msg.isSysEx()) hostMessage (msg.getSysExData(), (size_t) msg.getSysExDataSize(), true);
                else               hostMessage (msg.getRawData(), (size_t) msg.getRawDataSize(), false);
                return;
            }
            if (! msg.isSysEx()) return;
            const auto* d = msg.getSysExData();
            const auto n = (size_t) msg.getSysExDataSize();
            if (! port.isScriptSysEx (d, n)) return;
            juce::MidiInput* expected = nullptr;
            adopt.compare_exchange_strong (expected, source);   // the message thread takes it over
            return;
        }
        // the Cubase script through the device's Host port (relayed by the firmware): not for the listeners
        if (msg.isSysEx() && port.handleDeviceScriptSysEx (msg.getSysExData(), (size_t) msg.getSysExDataSize()))
            return;
        std::lock_guard<std::mutex> g (port.lock);
        if (msg.isSysEx())
        {
            for (auto* l : port.listeners) l->sysexFromDevice (msg.getSysExData(), (size_t) msg.getSysExDataSize());
            return;
        }
        const auto* d = msg.getRawData();
        const int n = msg.getRawDataSize();
        if (n < 2 || d[0] < 0x80 || d[0] >= 0xF0) return;   // channel voice only
        for (auto* l : port.listeners) l->midiFromDevice (d[0], d[1] & 0x7F, n > 2 ? (uint8_t) (d[2] & 0x7F) : (uint8_t) 0);
    }

    // a message from the Cubase script port (JUCE or WinMM reader); SysEx without F0/F7
    void hostMessage (const uint8_t* d, size_t n, bool sx)
    {
        port.hostRxAll.fetch_add (1);
        if (! sx) return;
        if (n > 0 && d[0] == 0xF0) { ++d; --n; }            // tolerate a leading F0
        if (n > 0 && d[n - 1] == 0xF7) --n;                  // and a trailing F7
        port.hostRxSysEx.fetch_add (1);
        port.hostLastSx = n >= 4 ? (int) d[3] : (n > 0 ? 0x100 | d[0] : 0x200);
        if (! port.isScriptSysEx (d, n)) return;
        port.hostRxScript.fetch_add (1);
        port.handleSelectSysEx (d, n);
    }

    bool hostOpen() const
    {
       #if JUCE_WINDOWS
        if (rawSel.isOpen()) return true;
       #endif
        return selIn != nullptr;
    }

    // --- devices (message thread) ---
    static juce::MidiDeviceInfo findDevice (const juce::Array<juce::MidiDeviceInfo>& list, const juce::String& wanted)
    {
        // exact name > starts with > contains; "MidiShip" must not pick the "MidiShip Host Select" port
        const bool sel = wanted.containsIgnoreCase (kSelectPortName);
        const auto ok = [sel] (const juce::MidiDeviceInfo& d)
        {
            return sel || (! d.name.containsIgnoreCase (kSelectPortName) && ! MidiShipPort::isDeviceHostPortName (d.name));
        };
        for (auto& d : list) if (ok (d) && d.name.equalsIgnoreCase (wanted)) return d;
        for (auto& d : list) if (ok (d) && d.name.startsWithIgnoreCase (wanted)) return d;
        for (auto& d : list) if (ok (d) && d.name.containsIgnoreCase (wanted)) return d;
        return {};
    }

    // The part of a Windows device identifier that names the USB device (input and output share it):
    // "\\?\usb#vid_303a&pid_1001&mi_00#7&2a&0&0000#{guid}\..." -> "usb#vid_303a&pid_1001&mi_00#7&2a&0&0000"
    static juce::String deviceKey (const juce::String& id)
    {
        auto s = id.toLowerCase();
        if (s.contains ("#{")) s = s.upToFirstOccurrenceOf ("#{", false, false);
        return s.fromLastOccurrenceOf ("\\", false, false);
    }

    static juce::MidiDeviceInfo findPaired (const juce::Array<juce::MidiDeviceInfo>& list, const juce::MidiDeviceInfo& other)
    {
        if (other.identifier.isEmpty()) return {};
        for (auto& d : list) if (d.name == other.name) return d;               // same name
        const auto key = deviceKey (other.identifier);
        if (key.length() > 8)
            for (auto& d : list)
                if (deviceKey (d.identifier) == key && ! MidiShipPort::isDeviceHostPortName (d.name)) return d;   // same USB device, main port
        return {};
    }

    // a virtual port (e.g. loopMIDI "MidiShip virtual" for Cubase) is never the device
    static bool isVirtualPortName (const juce::String& n)
    {
        // virtual ports (loopMIDI, IAC bus, a port for the Cubase script) are never taken for the device
        for (auto* k : { "host select", "virtual", "loopmidi", "loopback", "iac", "from cubase", "to cubase", " port", " bus" })
            if (n.containsIgnoreCase (k)) return true;
        return false;
    }

    // Wanted name first, then the names MidiShip-M may have on Windows (older firmware: "TinyUSB MIDI").
    static juce::MidiDeviceInfo findAny (const juce::Array<juce::MidiDeviceInfo>& list, const juce::String& wanted,
                                         const juce::String& hostPort)
    {
        for (auto n : { wanted, juce::String ("MidiShip-M"), juce::String ("MidiShip"), juce::String ("TinyUSB MIDI") })
            if (n.isNotEmpty())
                if (auto d = findDevice (list, n); d.identifier.isNotEmpty() && ! isVirtualPortName (d.name)
                                                   && ! MidiShipPort::isDeviceHostPortName (d.name)   // its second (Host) port
                                                   && (hostPort.isEmpty() || d.name != hostPort))   // the Cubase script's port
                    return d;
        return {};
    }

    void rescan (const juce::String& wanted)
    {
        const auto outs = juce::MidiOutput::getAvailableDevices();
        const auto ins  = juce::MidiInput::getAvailableDevices();
        const auto hostPort = port.getHostPortName();
        auto o = findAny (outs, wanted, hostPort);
        auto i = findAny (ins, wanted, hostPort);
        if (o.identifier.isNotEmpty() && (i.identifier.isEmpty() || findDevice (ins, wanted).identifier.isEmpty()))
            if (auto p = findPaired (ins, o); p.identifier.isNotEmpty()) i = p;   // input of the same device
        if (o.identifier.isEmpty() && i.identifier.isNotEmpty())
            o = findPaired (outs, i);
        const juce::ScopedLock sl (devLock);
        if (o.identifier != outId)   { out.reset(); outId = {}; if (o.identifier.isNotEmpty() && (out = juce::MidiOutput::openDevice (o.identifier))) outId = o.identifier; }
        if (i.identifier != inId)    { if (in) in->stop(); in.reset(); inId = {};
                                       if (i.identifier.isNotEmpty() && (in = juce::MidiInput::openDevice (i.identifier, this))) { in->start(); inId = i.identifier; } }
        connectedName = out != nullptr ? o.name : juce::String();
        {
            // the device's Host port (firmware with the relay): Cubase uses it, we talk through the device
            juce::String hostName;
            if (in != nullptr || out != nullptr)
                for (auto& d : ins) if (MidiShipPort::isDeviceHostPortName (d.name)) { hostName = d.name; break; }
            std::lock_guard<std::mutex> g (port.lock);
            port.deviceHostName = hostName;
        }
        // input found but could not be opened: on Windows usually because the DAW has it open
        inputState = in != nullptr ? 1 : (i.identifier.isNotEmpty() ? 2 : 0);
    }

    // --- Cubase script port (message thread) ---
    // Known name (chosen or learned before): open it. Otherwise (Auto) listen for up to 3 s on the other inputs,
    // virtual ports first (loopMIDI, IAC, Windows MIDI Services loopback), and keep the one the beacon arrives on.
    // Other inputs are opened only for that short probe: a hardware input may allow one program only.
    static bool looksVirtual (const juce::String& n)
    {
        for (auto* k : { "loopmidi", "virtual", "host select", "iac", "loopback", "midiship" })
            if (n.containsIgnoreCase (k)) return true;
        return false;
    }

    // MidiShip-M itself (its USB names), never sent a query
    static bool looksLikeDevice (const juce::String& n)
    {
        return n.containsIgnoreCase ("TinyUSB") || (n.containsIgnoreCase ("MidiShip") && ! isVirtualPortName (n));
    }

    static juce::MidiDeviceInfo pairedOutput (const juce::Array<juce::MidiDeviceInfo>& outs, const juce::String& inName)
    {
        for (auto& d : outs) if (d.name == inName) return d;
        auto base = inName;
        for (auto* suffix : { " In", " Input", " IN", "-In" })
            if (base.endsWith (suffix)) { base = base.dropLastCharacters ((int) std::strlen (suffix)); break; }
        for (auto& d : outs) if (d.name.startsWith (base) && d.name != base + " In") return d;
        return {};
    }

    void openHostPort (const juce::MidiDeviceInfo& i)
    {
        const juce::ScopedLock sl (devLock);
        if (i.identifier == selInId && hostOpen()) return;
        if (selIn) selIn->stop();
       #if JUCE_WINDOWS
        rawSel.close();
       #endif
        selIn.reset(); selInId = {}; selOut.reset(); selOutId = {}; selName = {};
        if (i.identifier.isEmpty()) return;
       #if JUCE_WINDOWS
        if (rawSel.open (i.name)) { selInId = i.identifier; selName = i.name; }
        else
       #endif
        if ((selIn = juce::MidiInput::openDevice (i.identifier, this)) != nullptr) { selIn->start(); selInId = i.identifier; selName = i.name; }
        const auto o = pairedOutput (juce::MidiOutput::getAvailableDevices(), i.name);
        if (o.identifier.isNotEmpty() && o.identifier != outId && (selOut = juce::MidiOutput::openDevice (o.identifier)) != nullptr)
        {
            selOutId = o.identifier;
            selOut->sendMessageNow (hostQuery());   // the script answers with its beacon
        }
    }

    static juce::MidiMessage hostQuery() { return juce::MidiMessage (MidiShipPort::kHostQuery, (int) sizeof (MidiShipPort::kHostQuery)); }

    void closeProbes()
    {
        for (auto& p : probes) if (p.second) p.second->stop();
        probes.clear();
        probeUntilMs = 0;
    }

    void rescanHost (const juce::String& choice, const juce::String& learned)
    {
        closeProbes();
        if (port.hostViaDevice())   // Cubase owns the device's Host port; we talk through the device
        {
            openHostPort ({});
            port.sendToHostScript (MidiShipPort::kHostQuery, (int) sizeof (MidiShipPort::kHostQuery));
            return;
        }
        const auto ins = juce::MidiInput::getAvailableDevices();
        // the chosen port first; if it is not there (renamed / deleted in loopMIDI), the learned one, the default name
        // (also works with an older script without the beacon), then the search as with Auto
        for (const auto& want : { choice, learned, juce::String (MidiShipPort::kDefaultHostPort) })
            for (auto& d : ins)
                if (want.isNotEmpty() && d.name == want && d.identifier != inId) { openHostPort (d); return; }
        if (hostOpen())
        {
            for (auto& d : ins) if (d.identifier == selInId) return;   // still there
            openHostPort ({});                                         // gone: search again
        }

        juce::Array<juce::MidiDeviceInfo> first, rest;
        for (auto& d : ins)
            if (d.identifier != inId && ! MidiShipPort::isDeviceHostPortName (d.name)) (looksVirtual (d.name) ? first : rest).add (d);
        const auto outs = juce::MidiOutput::getAvailableDevices();
        for (auto& d : (first.isEmpty() ? rest : first))
            if (auto p = juce::MidiInput::openDevice (d.identifier, this))
            {
                p->start();
                probes.emplace_back (d.name, std::move (p));
                // ask the script on this port to answer; only virtual ports, never the device
                if (looksVirtual (d.name) && ! looksLikeDevice (d.name))
                    if (const auto o = pairedOutput (outs, d.name); o.identifier.isNotEmpty() && o.identifier != outId)
                        if (auto q = juce::MidiOutput::openDevice (o.identifier))
                            q->sendMessageNow (hostQuery());
            }
        probeUntilMs = probes.empty() ? 0 : juce::Time::getMillisecondCounter() + 3000;
    }

    // returns the name of a newly adopted port (to remember), or empty
    juce::String pumpHost()
    {
        if (auto* a = adopt.exchange (nullptr))
            for (auto& p : probes)
                if (p.second.get() == a)
                {
                    const auto name = p.first;
                    closeProbes();
                    for (auto& d : juce::MidiInput::getAvailableDevices())
                        if (d.name == name) { openHostPort (d); return name; }
                    return {};
                }
        // after 3 s close the probes, except on virtual ports (loopMIDI...): those keep listening, so the port is
        // also found by an older script without the beacon, the first time it reports a selected track
        if (probeUntilMs != 0 && juce::Time::getMillisecondCounter() > probeUntilMs)
        {
            for (auto& p : probes)
                if (p.second != nullptr && ! looksVirtual (p.first)) { p.second->stop(); p.second.reset(); }
            probes.erase (std::remove_if (probes.begin(), probes.end(), [] (auto& p) { return p.second == nullptr; }), probes.end());
            probeUntilMs = 0;
        }
        return {};
    }

    std::vector<std::pair<juce::String, std::unique_ptr<juce::MidiInput>>> probes;
    juce::uint32 probeUntilMs = 0;
    std::atomic<juce::MidiInput*> adopt { nullptr };
    juce::String selName;

    int inputState = 0;            // 0 none, 1 open, 2 busy
    juce::uint32 lastRetryMs = 0;

    MidiShipPort& port;
    juce::CriticalSection devLock;
    std::unique_ptr<juce::MidiOutput> out, selOut;
    std::unique_ptr<juce::MidiInput>  in, selIn;
   #if JUCE_WINDOWS
    RawHostInput rawSel;
   #endif
    juce::String outId, inId, selInId, selOutId, connectedName;
    juce::MidiDeviceListConnection deviceWatch;
    juce::Time ownerFileTime;
};

//==============================================================================
MidiShipPort::MidiShipPort()
{
    selfRef = this;
    selfToken = ((uint64_t) juce::Random::getSystemRandom().nextInt64()) | 1;
    win = std::make_unique<WinImpl> (*this);
    win->ownerFileTime = ownerFile().getLastModificationTime();
    loadHostPortSettings();

    auto weak = selfRef;
    win->deviceWatch = juce::MidiDeviceListConnection::make ([weak]
    {
        if (auto* self = weak.get())
        {
            self->rescan();
            self->rescanHostPort();
            if (self->onDevicesChanged) self->onDevicesChanged();
        }
    });
    rescan();
    rescanHostPort();
}

MidiShipPort::~MidiShipPort()
{
    win.reset();
}

uint64_t MidiShipPort::nowHostTime() noexcept
{
    // host time on Windows = nanoseconds of the high-resolution counter
    return (uint64_t) (juce::Time::getMillisecondCounterHiRes() * 1.0e6);
}
uint64_t MidiShipPort::nanosToHostTime (uint64_t ns) noexcept  { return ns; }
int64_t  MidiShipPort::hostTimeToNanos (int64_t ht) noexcept   { return ht; }

void MidiShipPort::sendShort (uint8_t status, uint8_t d1, uint8_t d2, uint64_t hostTime)
{
    const uint8_t b[3] = { status, (uint8_t) (d1 & 0x7F), (uint8_t) (d2 & 0x7F) };
    const int h = status & 0xF0;
    win->push (b, (uint8_t) ((h == 0xC0 || h == 0xD0) ? 2 : 3), hostTime);
}

void MidiShipPort::sendCC14 (int channel0, int cc, int value14, bool hiRes, uint64_t hostTime)
{
    value14 = juce::jlimit (0, 16383, value14);
    const auto st = (uint8_t) (0xB0 | (channel0 & 0x0F));
    // MSB and LSB in one FIFO entry: delivered back to back, the firmware applies the pair once
    uint8_t b[6] = { st, (uint8_t) (cc & 0x7F), (uint8_t) (value14 >> 7), st, (uint8_t) ((cc + 32) & 0x7F), (uint8_t) (value14 & 0x7F) };
    if (hiRes && cc + 32 <= 127)
    {
        win->push (b, 3, hostTime);
        win->push (b + 3, 3, hostTime);
    }
    else
        win->push (b, 3, hostTime);
}

void MidiShipPort::sendSysEx (const uint8_t* payload, size_t size)
{
    if (size == 0 || size > 512) return;
    win->pushSysEx (payload, size);
}

void MidiShipPort::addListener (Listener* l)
{
    std::lock_guard<std::mutex> g (lock);
    listeners.push_back (l);
}

void MidiShipPort::removeListener (Listener* l)
{
    std::lock_guard<std::mutex> g (lock);
    listeners.erase (std::remove (listeners.begin(), listeners.end(), l), listeners.end());
}

void MidiShipPort::setPreferredName (const juce::String& name)
{
    {
        std::lock_guard<std::mutex> g (lock);
        if (preferredName == name) return;
        preferredName = name.isNotEmpty() ? name : juce::String ("MidiShip-M");
    }
    rescan();
}

juce::String MidiShipPort::getPreferredName() const
{
    std::lock_guard<std::mutex> g (lock);
    return preferredName;
}

juce::String MidiShipPort::getConnectedName() const
{
    std::lock_guard<std::mutex> g (lock);
    return connectedName;
}

juce::StringArray MidiShipPort::getDestinationNames() const
{
    juce::StringArray names;
    for (auto& d : juce::MidiOutput::getAvailableDevices())
        if (! d.name.containsIgnoreCase (kSelectPortName)) names.add (d.name);
    return names;
}

void MidiShipPort::rescan()
{
    juce::String wanted;
    {
        std::lock_guard<std::mutex> g (lock);
        wanted = preferredName;
    }
    win->rescan (wanted);
    destination.store (win->out != nullptr ? 1u : 0u, std::memory_order_release);
    inputStatus = win->inputState;
    std::lock_guard<std::mutex> g (lock);
    connectedName = win->connectedName;
}

// Owner arbitration between processes (a host may run plug-ins in separate processes):
// the claiming instance writes its token into %TEMP%\midiship-link-host-owner.txt; the others see the file change.
void MidiShipPort::rescanHostPort (bool forget)
{
    juce::String c, l;
    {
        std::lock_guard<std::mutex> g (lock);
        if (forget) hostLearned = {};
        c = hostChoice; l = hostLearned;
    }
    if (forget) { win->openHostPort ({}); surfaceConnected = false; }
    win->rescanHost (c, l);
}

juce::StringArray MidiShipPort::getHostPortCandidates() const
{
    juce::StringArray names;
    if (const auto h = getDeviceHostPortName(); h.isNotEmpty()) names.add (h);   // through the device (simplest)
    for (auto& d : juce::MidiInput::getAvailableDevices())
        if (d.identifier != win->inId && ! isDeviceHostPortName (d.name)) names.add (d.name);
    return names;
}

void MidiShipPort::pumpOwnership()
{
    if (const auto learned = win->pumpHost(); learned.isNotEmpty())
    {
        {
            std::lock_guard<std::mutex> g (lock);
            hostLearned = learned;
        }
        surfaceConnected = true;   // the script's beacon arrived on it
        saveHostPortSettings();
    }
    // the device input is busy (the DAW holds it): try again every 2 s
    if (inputStatus.load() == 2 && juce::Time::getMillisecondCounter() - win->lastRetryMs > 2000)
    {
        win->lastRetryMs = juce::Time::getMillisecondCounter();
        rescan();
    }
    const auto f = ownerFile();
    if (claimToPost.exchange (false))
    {
        const auto o = owner.load();
        if (o != 0 && o != kExternal)
        {
            f.replaceWithText (juce::String ((juce::int64) selfToken));
            win->ownerFileTime = f.getLastModificationTime();
            return;
        }
    }
    const auto t = f.getLastModificationTime();
    if (t != win->ownerFileTime)
    {
        win->ownerFileTime = t;
        const auto token = (uint64_t) f.loadFileAsString().trim().getLargeIntValue();
        if (token != 0 && token != selfToken && owner.exchange (kExternal) != kExternal)
            ownerSeq.fetch_add (1);
    }
}

bool MidiShipPort::hostScriptPortFound() const
{
    const juce::ScopedLock sl (win->devLock);
    return win->selOut != nullptr;
}

bool MidiShipPort::hostPortOpen() const { return win->hostOpen(); }

void MidiShipPort::sendToHostScriptPort (const uint8_t* bytes, int n)
{
    if (n <= 0) return;
    const juce::ScopedLock sl (win->devLock);
    if (win->selOut != nullptr) win->selOut->sendMessageNow (juce::MidiMessage (bytes, n));
}

void MidiShipPort::enableSurface() {}   // Logic's Mackie surface: macOS only

juce::String MidiShipPort::getSelectedStripName() const
{
    if (! haveFullName.load()) return {};
    std::lock_guard<std::mutex> g (lock);
    return selectedFullName;
}

// "MidiShip Host Select" port (Cubase MIDI Remote script). d = SysEx without F0/F7.

#endif
