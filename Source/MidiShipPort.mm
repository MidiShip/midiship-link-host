// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MidiShipPort.h"

#include <CoreMIDI/CoreMIDI.h>
#include <mach/mach_time.h>
#include <notify.h>
#include <stdlib.h>

// MidiShip Link Host: its own virtual Mackie port
#define MS_SURFACE_NAME CFSTR ("MidiShip Link Host Surface")
#define MS_SURFACE_ID   0x4D534853
#include <unistd.h>

// Classic CoreMIDI (MIDI 1.0 byte API) — works on macOS 10.13+. Some calls are deprecated on macOS 11+,
// but still supported; the warning is silenced for this file.
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace midi1
{
    // MIDI 1.0 bytes -> words in the internal format (UMP MIDI 1.0: type 2 channel voice, type 3 SysEx7),
    // so the existing parsers stay unchanged. One parser per input stream (keeps running status / SysEx).
    struct BytesToWords
    {
        uint8_t status = 0, data[2] {}; int have = 0;
        bool inSx = false; std::vector<uint8_t> sx;

        static int dataLen (uint8_t st) { const int h = st & 0xF0; return (h == 0xC0 || h == 0xD0) ? 1 : 2; }

        template <typename Emit> void sysexOut (Emit&& emit)
        {
            std::vector<uint32_t> w;
            const size_t size = sx.size();
            if (size == 0) { w.push_back (0x30000000u); w.push_back (0); }
            for (size_t pos = 0; pos < size; pos += 6)
            {
                const size_t n = std::min ((size_t) 6, size - pos);
                const uint32_t st = size <= 6 ? 0 : (pos == 0 ? 1 : (pos + n >= size ? 3 : 2));
                uint8_t b[6] {};
                for (size_t k = 0; k < n; ++k) b[k] = sx[pos + k] & 0x7F;
                w.push_back ((0x3u << 28) | (st << 20) | ((uint32_t) n << 16) | ((uint32_t) b[0] << 8) | b[1]);
                w.push_back (((uint32_t) b[2] << 24) | ((uint32_t) b[3] << 16) | ((uint32_t) b[4] << 8) | b[5]);
            }
            emit (w.data(), (uint32_t) w.size());
            sx.clear();
        }

        template <typename Emit> void feed (const uint8_t* b, size_t n, Emit&& emit)
        {
            for (size_t i = 0; i < n; ++i)
            {
                const uint8_t c = b[i];
                if (c >= 0xF8) continue;                                  // realtime: ignore
                if (c == 0xF0) { inSx = true; sx.clear(); continue; }
                if (c == 0xF7) { if (inSx) { inSx = false; sysexOut (emit); } continue; }
                if (c & 0x80)
                {
                    if (inSx) { inSx = false; sysexOut (emit); }
                    status = c < 0xF0 ? c : 0; have = 0;                  // system common: drop
                    continue;
                }
                if (inSx) { if (sx.size() < 1024) sx.push_back (c); continue; }
                if (status == 0) continue;
                data[have++] = c;
                if (have == dataLen (status))
                {
                    const uint32_t w = (0x2u << 28) | ((uint32_t) status << 16) | ((uint32_t) data[0] << 8) | (have == 2 ? data[1] : 0);
                    emit (&w, 1u);
                    have = 0;                                             // running status stays
                }
            }
        }

        template <typename Emit> void feed (const MIDIPacketList* list, Emit&& emit)
        {
            const MIDIPacket* p = &list->packet[0];
            for (UInt32 i = 0; i < list->numPackets; ++i)
            {
                feed (p->data, p->length, emit);
                p = MIDIPacketNext (p);
            }
        }
    };

    // Internal words (types 2 and 3) -> MIDI 1.0 bytes.
    static size_t wordsToBytes (const uint32_t* w, size_t n, uint8_t* out, size_t cap)
    {
        static constexpr uint8_t sizes[16] = { 1,1,1,2,2,4,1,1,2,2,2,3,3,4,4,4 };
        size_t o = 0;
        for (size_t i = 0; i < n; i += sizes[w[i] >> 28])
        {
            const uint32_t t = w[i] >> 28;
            if (t == 0x2)
            {
                const auto st = (uint8_t) ((w[i] >> 16) & 0xFF);
                const int len = 1 + BytesToWords::dataLen (st);
                if (o + (size_t) len > cap) break;
                out[o++] = st; out[o++] = (uint8_t) ((w[i] >> 8) & 0x7F);
                if (len == 3) out[o++] = (uint8_t) (w[i] & 0x7F);
            }
            else if (t == 0x3 && i + 1 < n)
            {
                const uint32_t st = (w[i] >> 20) & 0xF, c = std::min (6u, (w[i] >> 16) & 0xF);
                const uint8_t b[6] = { (uint8_t) ((w[i] >> 8) & 0x7F), (uint8_t) (w[i] & 0x7F),
                                       (uint8_t) ((w[i + 1] >> 24) & 0x7F), (uint8_t) ((w[i + 1] >> 16) & 0x7F),
                                       (uint8_t) ((w[i + 1] >> 8) & 0x7F), (uint8_t) (w[i + 1] & 0x7F) };
                if (o + c + 2 > cap) break;
                if (st == 0 || st == 1) out[o++] = 0xF0;
                for (uint32_t k = 0; k < c; ++k) out[o++] = b[k];
                if (st == 0 || st == 3) out[o++] = 0xF7;
            }
        }
        return o;
    }

    // Builds one MIDIPacketList (one packet, one time stamp) from internal words.
    struct PacketBuf
    {
        alignas (8) Byte buf[2048];
        MIDIPacketList* list() { return reinterpret_cast<MIDIPacketList*> (buf); }
        bool fill (const uint32_t* w, size_t n, MIDITimeStamp t)
        {
            uint8_t bytes[1536];
            const size_t len = wordsToBytes (w, n, bytes, sizeof (bytes));
            if (len == 0) return false;
            auto* pkt = MIDIPacketListInit (list());
            return MIDIPacketListAdd (list(), sizeof (buf), pkt, t, len, bytes) != nullptr;
        }
    };

    static BytesToWords deviceIn, selectIn, surfaceIn;   // one MidiShipPort per process (SharedResourcePointer)
}

static const char* const kClaimNotification = "com.midiship.link.owner";

namespace
{
    const mach_timebase_info_data_t& timebase()
    {
        static mach_timebase_info_data_t tb = [] { mach_timebase_info_data_t t {}; mach_timebase_info (&t); return t; }();
        return tb;
    }

    juce::String endpointName (MIDIEndpointRef ep)
    {
        CFStringRef str = nullptr;
        if (MIDIObjectGetStringProperty (ep, kMIDIPropertyDisplayName, &str) != noErr || str == nullptr)
            if (MIDIObjectGetStringProperty (ep, kMIDIPropertyName, &str) != noErr || str == nullptr)
                return {};
        auto s = juce::String::fromCFString (str);
        CFRelease (str);
        return s;
    }

    // Best match: exact name > name starts with the substring > contains the substring.
    template <typename CountFn, typename GetFn>
    MIDIEndpointRef findEndpoint (const juce::String& wanted, CountFn count, GetFn get, juce::String& nameOut)
    {
        MIDIEndpointRef best = 0;
        int bestScore = 0;
        for (ItemCount i = 0, n = count(); i < n; ++i)
        {
            auto ep = get (i);
            auto name = endpointName (ep);
            // the device's second (Host) port is the Cubase surface's, never the device itself
            if (MidiShipPort::isDeviceHostPortName (name) && ! wanted.containsIgnoreCase ("Host")) continue;
            int score = 0;
            if (name.equalsIgnoreCase (wanted))                     score = 3;
            else if (name.startsWithIgnoreCase (wanted))            score = 2;
            else if (name.containsIgnoreCase (wanted))              score = 1;
            if (score > bestScore) { best = ep; bestScore = score; nameOut = name; }
        }
        return best;
    }
}

uint64_t MidiShipPort::nowHostTime() noexcept { return mach_absolute_time(); }

uint64_t MidiShipPort::nanosToHostTime (uint64_t ns) noexcept
{
    const auto& tb = timebase();
    return (uint64_t) ((__uint128_t) ns * tb.denom / tb.numer);
}

int64_t MidiShipPort::hostTimeToNanos (int64_t ht) noexcept
{
    const auto& tb = timebase();
    return (int64_t) ((__int128_t) ht * tb.numer / tb.denom);
}

MidiShipPort::MidiShipPort()
{
    selfRef = this;

    // Shared notification name: owner arbitration runs between all MidiShip plug-in instances.
    // Another process (Logic may host plug-ins out of process) claimed the device: we stop sending.
    selfToken = (((uint64_t) arc4random()) << 32 | arc4random()) | 1;
    notify_register_check (kClaimNotification, &notifyPostToken);
    notify_register_dispatch (kClaimNotification, &notifyListenToken, dispatch_get_main_queue(), ^(int token)
    {
        uint64_t pid = 0;
        notify_get_state (token, &pid);
        if (pid != 0 && pid != selfToken && owner.exchange (kExternal) != kExternal)
            ownerSeq.fetch_add (1);
    });
    auto weak = selfRef;
    MIDIClientRef c = 0;
    OSStatus err = MIDIClientCreateWithBlock (CFSTR ("MidiShip Link Host"), &c, ^(const MIDINotification* n) {
        if (n->messageID == kMIDIMsgSetupChanged)
            juce::MessageManager::callAsync ([weak]
            {
                if (auto* self = weak.get())
                {
                    self->rescan();
                    self->rescanHostPort();
                    if (self->onDevicesChanged) self->onDevicesChanged();
                }
            });
    });
    client = c;
    if (err != noErr) setupError = (int) err;

    MIDIPortRef op = 0;
    err = MIDIOutputPortCreate (c, CFSTR ("MidiShip Link Host Out"), &op);
    if (err != noErr && setupError == 0) setupError = (int) err;
    outPort = op;

    MIDIPortRef ip = 0;
    err = MIDIInputPortCreateWithBlock (c, CFSTR ("MidiShip Link Host In"), &ip,
        ^(const MIDIPacketList* list, void*) {
            midi1::deviceIn.feed (list, [this] (const uint32_t* w, uint32_t n) { handlePacketWords (w, n); });
        });
    inPort = ip;
    if (err != noErr && setupError == 0) setupError = (int) err;

    // IAC bus "MidiShip Select": the Cubase MIDI Remote script sends the selected track's name there
    // (F0 7D 4D 53 50 <name> F7). The bus exists before Cubase starts, unlike our own virtual ports.
    MIDIPortRef sp = 0;
    if (MIDIInputPortCreateWithBlock (c, CFSTR ("MidiShip Link Host Select In"), &sp,
            ^(const MIDIPacketList* list, void* from) {
                selectFrom = (uint32_t) (uintptr_t) from;   // the source (refCon given when connecting it)
                midi1::selectIn.feed (list, [this] (const uint32_t* w, uint32_t n) { handleSelectWords (w, n); });
            }) == noErr)
        selectPort = sp;

    loadHostPortSettings();
    rescan();
    rescanHostPort();
}

MidiShipPort::~MidiShipPort()
{
    masterReference.clear();
    if (surfaceDst != 0) MIDIEndpointDispose (surfaceDst);
    if (surfaceSrc != 0) MIDIEndpointDispose (surfaceSrc);
    if (notifyListenToken >= 0) notify_cancel (notifyListenToken);
    if (notifyPostToken >= 0)   notify_cancel (notifyPostToken);
    // The port lives while at least one plug-in instance is alive. Silence the callbacks first.
    if (inPort != 0)  MIDIPortDispose (inPort);
    if (selectPort != 0) MIDIPortDispose (selectPort);
    if (outPort != 0) MIDIPortDispose (outPort);
    if (client != 0)  MIDIClientDispose (client);
}

void MidiShipPort::handlePacketWords (const uint32_t* words, uint32_t count)
{
    uint32_t i = 0;
    while (i < count)
    {
        const uint32_t w = words[i];
        const uint32_t type = w >> 28;
        // UMP length in words by message type
        static constexpr uint8_t sizes[16] = { 1,1,1,2,2,4,1,1,2,2,2,3,3,4,4,4 };
        const uint32_t len = sizes[type];

        if (type == 0x2) // MIDI 1.0 channel voice
        {
            const auto status = (uint8_t) ((w >> 16) & 0xFF);
            const auto d1     = (uint8_t) ((w >> 8) & 0x7F);
            const auto d2     = (uint8_t) (w & 0x7F);
            std::lock_guard<std::mutex> g (lock);
            for (auto* l : listeners)
                l->midiFromDevice (status, d1, d2);
        }
        else if (type == 0x3 && i + 1 < count) // SysEx 7-bit, up to 6 bytes per packet
        {
            const uint32_t st = (w >> 20) & 0xF, n = juce::jmin (6u, (w >> 16) & 0xF);
            const uint8_t b[6] = { (uint8_t) ((w >> 8) & 0x7F), (uint8_t) (w & 0x7F),
                                   (uint8_t) ((words[i + 1] >> 24) & 0x7F), (uint8_t) ((words[i + 1] >> 16) & 0x7F),
                                   (uint8_t) ((words[i + 1] >> 8) & 0x7F), (uint8_t) (words[i + 1] & 0x7F) };
            if (st == 0 || st == 1) sysexIn.clear();
            if (sysexIn.size() < 1024) sysexIn.insert (sysexIn.end(), b, b + n);
            if (st == 0 || st == 3)
            {
                // the Cubase script through the device's Host port (relayed by the firmware): not for the listeners
                if (! handleDeviceScriptSysEx (sysexIn.data(), sysexIn.size()))
                {
                    std::lock_guard<std::mutex> g (lock);
                    for (auto* l : listeners)
                        l->sysexFromDevice (sysexIn.data(), sysexIn.size());
                }
                sysexIn.clear();
            }
        }
        i += len;
    }
}

void MidiShipPort::sendShort (uint8_t status, uint8_t d1, uint8_t d2, uint64_t hostTime)
{
    const auto dest = (MIDIEndpointRef) destination.load (std::memory_order_acquire);
    if (dest == 0 || outPort == 0)
        return;

    uint32_t word = (0x2u << 28) | ((uint32_t) status << 16) | ((uint32_t) (d1 & 0x7F) << 8) | (d2 & 0x7F);

    midi1::PacketBuf pb;
    if (pb.fill (&word, 1, (MIDITimeStamp) hostTime))
        MIDISend ((MIDIPortRef) outPort, dest, pb.list());
}

void MidiShipPort::sendCC14 (int channel0, int cc, int value14, bool hiRes, uint64_t hostTime)
{
    const auto dest = (MIDIEndpointRef) destination.load (std::memory_order_acquire);
    if (dest == 0 || outPort == 0)
        return;

    value14 = juce::jlimit (0, 16383, value14);
    const uint8_t status = (uint8_t) (0xB0 | (channel0 & 0x0F));

    uint32_t words[2];
    uint32_t n = 0;
    words[n++] = (0x2u << 28) | ((uint32_t) status << 16) | ((uint32_t) (cc & 0x7F) << 8) | (uint32_t) (value14 >> 7);
    if (hiRes && cc + 32 <= 127)
        words[n++] = (0x2u << 28) | ((uint32_t) status << 16) | ((uint32_t) ((cc + 32) & 0x7F) << 8) | (uint32_t) (value14 & 0x7F);

    // MSB and LSB in one packet with one time stamp, so the firmware never sees an intermediate step.
    midi1::PacketBuf pb;
    if (pb.fill (words, n, (MIDITimeStamp) hostTime))
        MIDISend ((MIDIPortRef) outPort, dest, pb.list());
}

void MidiShipPort::sendSysEx (const uint8_t* payload, size_t size)
{
    const auto dest = (MIDIEndpointRef) destination.load (std::memory_order_acquire);
    if (dest == 0 || outPort == 0 || size == 0 || size > 512)
        return;

    std::vector<uint32_t> words;
    for (size_t pos = 0; pos < size; pos += 6)
    {
        const size_t n = juce::jmin ((size_t) 6, size - pos);
        const uint32_t st = size <= 6 ? 0 : (pos == 0 ? 1 : (pos + n >= size ? 3 : 2));
        uint8_t b[6] {};
        for (size_t k = 0; k < n; ++k) b[k] = payload[pos + k] & 0x7F;
        words.push_back ((0x3u << 28) | (st << 20) | ((uint32_t) n << 16) | ((uint32_t) b[0] << 8) | b[1]);
        words.push_back (((uint32_t) b[2] << 24) | ((uint32_t) b[3] << 16) | ((uint32_t) b[4] << 8) | b[5]);
    }

    midi1::PacketBuf pb;
    if (pb.fill (words.data(), words.size(), 0))
        MIDISend ((MIDIPortRef) outPort, dest, pb.list());
}

// Destination to the script: same name as the source it talks from (IAC bus, virtual port), else the default name
static MIDIEndpointRef findHostDestination (const juce::String& name)
{
    for (auto want : { name, juce::String (MidiShipPort::kDefaultHostPort) })
        if (want.isNotEmpty())
            for (ItemCount i = 0, n = MIDIGetNumberOfDestinations(); i < n; ++i)
                if (auto d = MIDIGetDestination (i); endpointName (d) == want)
                    return d;
    return 0;
}

bool MidiShipPort::hostScriptPortFound() const { return findHostDestination (getHostPortName()) != 0; }

juce::StringArray MidiShipPort::getHostPortCandidates() const
{
    juce::StringArray names;
    if (const auto h = getDeviceHostPortName(); h.isNotEmpty()) names.add (h);   // through the device (simplest)
    for (ItemCount i = 0, n = MIDIGetNumberOfSources(); i < n; ++i)
    {
        auto s = MIDIGetSource (i);
        if (s == (MIDIEndpointRef) connectedSource || s == (MIDIEndpointRef) surfaceSrc) continue;
        if (endpointName (s).containsIgnoreCase ("MidiShip Link") || isDeviceHostPortName (endpointName (s))) continue;
        names.addIfNotAlreadyThere (endpointName (s));
    }
    return names;
}

// A port made by an app (no hardware entity) or an IAC bus: the only places a query may go
static bool isVirtualDestination (MIDIEndpointRef d)
{
    MIDIEntityRef ent = 0;
    if (MIDIEndpointGetEntity (d, &ent) != noErr || ent == 0) return true;
    MIDIDeviceRef dev = 0;
    if (MIDIEntityGetDevice (ent, &dev) != noErr || dev == 0) return true;
    CFStringRef owner = nullptr;
    bool iac = false;
    if (MIDIObjectGetStringProperty (dev, kMIDIPropertyDriverOwner, &owner) == noErr && owner != nullptr)
    {
        iac = juce::String::fromCFString (owner).containsIgnoreCase ("IACDriver");
        CFRelease (owner);
    }
    return iac;
}

static void sendQueryTo (uint32_t outPort, MIDIEndpointRef dest)
{
    alignas (8) Byte buf[256];
    auto* list = reinterpret_cast<MIDIPacketList*> (buf);
    auto* pkt = MIDIPacketListInit (list);
    if (MIDIPacketListAdd (list, sizeof (buf), pkt, 0, sizeof (MidiShipPort::kHostQuery), MidiShipPort::kHostQuery) != nullptr)
        MIDISend ((MIDIPortRef) outPort, dest, list);
}

void MidiShipPort::rescanHostPort (bool forget)
{
    if (forget)
    {
        {
            std::lock_guard<std::mutex> g (lock);
            hostLearned = {};
        }
        learnedSource = 0;
        lastScriptSource = 0;
        surfaceConnected = false;
    }
    if (hostViaDevice())   // the Cubase surface is on the device's Host port: talk through the device
    {
        hostOnlySource = 0xFFFFFFFFu;   // ignore the script on other ports
        hostDest = 0;
        sendToHostScript (kHostQuery, (int) sizeof (kHostQuery));
        return;
    }
    const auto choice = getHostPortChoice();
    MIDIEndpointRef only = 0;
    if (choice.isNotEmpty())
        for (ItemCount i = 0, n = MIDIGetNumberOfSources(); i < n && only == 0; ++i)
            if (auto s = MIDIGetSource (i); endpointName (s) == choice) only = s;
    hostOnlySource = only != 0 ? (uint32_t) only : 0u;   // the chosen port is missing: accept the script from any port
    hostDest = (uint32_t) findHostDestination (getHostPortName());

    // ask the script to answer (it no longer sends its beacon all the time): the known port, or (Auto, nothing
    // known) every virtual port / IAC bus. Never the device, never our own ports.
    if (outPort == 0) return;
    const auto dev = (MIDIEndpointRef) destination.load (std::memory_order_acquire);
    if (const auto known = (MIDIEndpointRef) hostDest.load(); known != 0 && known != dev)
        sendQueryTo (outPort, known);
    else if (choice.isEmpty())
        for (ItemCount i = 0, n = MIDIGetNumberOfDestinations(); i < n; ++i)
        {
            auto d = MIDIGetDestination (i);
            const auto name = endpointName (d);
            if (d == dev || name.containsIgnoreCase ("MidiShip Link") || name.containsIgnoreCase ("MidiShip-M")) continue;
            if (isVirtualDestination (d)) sendQueryTo (outPort, d);
        }
}

void MidiShipPort::pumpHostPort()
{
    if (hostViaDevice()) return;
    const auto src = lastScriptSource.load();
    if (src == 0 || src == learnedSource) return;
    learnedSource = src;
    const auto name = endpointName ((MIDIEndpointRef) src);
    if (name.isEmpty()) return;
    bool changed = false;
    {
        std::lock_guard<std::mutex> g (lock);
        changed = hostLearned != name;
        hostLearned = name;
    }
    if (changed) saveHostPortSettings();
    hostDest = (uint32_t) findHostDestination (name);
}

bool MidiShipPort::hostPortOpen() const { return selectPort != 0; }

void MidiShipPort::sendToHostScriptPort (const uint8_t* bytes, int n)
{
    auto dest = (MIDIEndpointRef) hostDest.load();
    if (dest == 0) dest = findHostDestination (getHostPortName());
    if (dest == 0 || outPort == 0 || n <= 0 || n > 64) return;
    alignas (8) Byte buf[256];
    auto* list = reinterpret_cast<MIDIPacketList*> (buf);
    auto* pkt = MIDIPacketListInit (list);
    if (MIDIPacketListAdd (list, sizeof (buf), pkt, 0, (ByteCount) n, bytes) != nullptr)
        MIDISend ((MIDIPortRef) outPort, dest, list);
}

//==============================================================================
// Mackie Control surface for Logic (selection follow)
void MidiShipPort::enableSurface()
{
    if (surfaceDst != 0 || client == 0) return;
    // Already in the system (another host process, e.g. AUHostingService): do not create a second one,
    // Logic would add another Mackie Control for it. Checked at most every 2 s.
    {
        static std::atomic<juce::uint32> lastCheck { 0 };
        const auto now = juce::Time::getMillisecondCounter();
        if (lastCheck.load() != 0 && now - lastCheck.load() < 2000) return;
        lastCheck = now;
        for (ItemCount i = 0, n = MIDIGetNumberOfSources(); i < n; ++i)
        {
            CFStringRef name = nullptr;
            if (MIDIObjectGetStringProperty (MIDIGetSource (i), kMIDIPropertyName, &name) == noErr && name != nullptr)
            {
                const bool same = CFStringCompare (name, MS_SURFACE_NAME, 0) == kCFCompareEqualTo;
                CFRelease (name);
                if (same) return;
            }
        }
    }
    MIDIEndpointRef src = 0, dst = 0;
    if (MIDISourceCreate ((MIDIClientRef) client, MS_SURFACE_NAME, &src) == noErr)
    {
        MIDIObjectSetIntegerProperty (src, kMIDIPropertyUniqueID, MS_SURFACE_ID);   // stable: Logic remembers the setup
        surfaceSrc = src;
    }
    auto weak = selfRef;
    if (MIDIDestinationCreateWithBlock ((MIDIClientRef) client, MS_SURFACE_NAME, &dst,
            ^(const MIDIPacketList* list, void*) {
                midi1::surfaceIn.feed (list, [this] (const uint32_t* w, uint32_t n) { handleSurfaceWords (w, n); });
            }) == noErr)
    {
        MIDIObjectSetIntegerProperty (dst, kMIDIPropertyUniqueID, MS_SURFACE_ID + 1);
        surfaceDst = dst;
    }
    juce::ignoreUnused (weak);
}

void MidiShipPort::handleSurfaceWords (const uint32_t* words, uint32_t count)
{
    static constexpr uint8_t sizes[16] = { 1,1,1,2,2,4,1,1,2,2,2,3,3,4,4,4 };
    for (uint32_t i = 0; i < count; i += sizes[words[i] >> 28])
    {
        const uint32_t w = words[i];
        const uint32_t type = w >> 28;
        if (type == 0x2)
        {
            const auto status = (uint8_t) ((w >> 16) & 0xFF);
            const auto d1 = (uint8_t) ((w >> 8) & 0x7F), d2 = (uint8_t) (w & 0x7F);
            if ((status & 0xF0) == 0x90 && d1 >= 0x18 && d1 < 0x20)   // SELECT LED of strip d1 - 0x18
            {
                const int s = d1 - 0x18;
                if (d2 > 0) { if (selectedStrip.exchange (s) != s) surfaceSeq.fetch_add (1); }
                else
                {
                    int cur = s;
                    if (selectedStrip.compare_exchange_strong (cur, -1)) surfaceSeq.fetch_add (1);
                }
            }
        }
        else if (type == 0x3 && i + 1 < count)
        {
            const uint32_t st = (w >> 20) & 0xF, n = juce::jmin (6u, (w >> 16) & 0xF);
            const uint8_t b[6] = { (uint8_t) ((w >> 8) & 0x7F), (uint8_t) (w & 0x7F),
                                   (uint8_t) ((words[i + 1] >> 24) & 0x7F), (uint8_t) ((words[i + 1] >> 16) & 0x7F),
                                   (uint8_t) ((words[i + 1] >> 8) & 0x7F), (uint8_t) (words[i + 1] & 0x7F) };
            if (st == 0 || st == 1) surfaceSx.clear();
            if (surfaceSx.size() < 256) surfaceSx.insert (surfaceSx.end(), b, b + n);
            if (st == 0 || st == 3)
            {
                if (surfaceSx.size() >= 4 && surfaceSx[0] == 0x7D && surfaceSx[1] == 0x4D && surfaceSx[2] == 0x53 && surfaceSx[3] == 0x50)
                {
                    // same message as on the IAC bus: reuse that parser
                    std::vector<uint32_t> again;
                    const size_t size = surfaceSx.size();
                    for (size_t pos = 0; pos < size; pos += 6)
                    {
                        const size_t k = juce::jmin ((size_t) 6, size - pos);
                        const uint32_t s2 = size <= 6 ? 0 : (pos == 0 ? 1 : (pos + k >= size ? 3 : 2));
                        uint8_t bb[6] {};
                        for (size_t q = 0; q < k; ++q) bb[q] = surfaceSx[pos + q];
                        again.push_back ((0x3u << 28) | (s2 << 20) | ((uint32_t) k << 16) | ((uint32_t) bb[0] << 8) | bb[1]);
                        again.push_back (((uint32_t) bb[2] << 24) | ((uint32_t) bb[3] << 16) | ((uint32_t) bb[4] << 8) | bb[5]);
                    }
                    handleSelectWords (again.data(), (uint32_t) again.size());
                }
                else surfaceSysEx();
                surfaceSx.clear();
            }
        }
    }
}

// CoreMIDI thread. surfaceSx: SysEx without F0/F7: 00 00 66 14 <cmd> ...
void MidiShipPort::surfaceSysEx()
{
    const auto& d = surfaceSx;
    if (d.size() < 5 || d[0] != 0x00 || d[1] != 0x00 || d[2] != 0x66 || (d[3] != 0x14 && d[3] != 0x15)) return;
    static const uint8_t serial[7] = { 'M', 'S', 'H', '0', '0', '0', '1' };   // own serial number
    switch (d[4])
    {
        case 0x00:   // device query -> host connection query (serial + challenge)
            surfaceSend ({ 0x00, 0x00, 0x66, 0x14, 0x01, serial[0], serial[1], serial[2], serial[3], serial[4], serial[5], serial[6], 0, 0, 0, 0 });
            break;
        case 0x02:   // host connection reply -> confirmation
            surfaceSend ({ 0x00, 0x00, 0x66, 0x14, 0x03, serial[0], serial[1], serial[2], serial[3], serial[4], serial[5], serial[6] });
            surfaceConnected = true;
            break;
        case 0x13:   // version request
            surfaceSend ({ 0x00, 0x00, 0x66, 0x14, 0x14, 'V', '1', '.', '0', '2' });
            break;
        case 0x12:   // LCD: offset, text. Top row 0..55 = track names, 7 chars per strip
        {
            if (d.size() < 6) break;
            surfaceConnected = true;
            const int off = d[5];
            bool touchesSelected = false;
            const int sel = selectedStrip.load();
            {
                std::lock_guard<std::mutex> g (lock);
                for (size_t k = 6; k < d.size(); ++k)
                {
                    const int pos = off + (int) (k - 6);
                    if (pos < 56) { lcdTop[pos] = (char) d[k]; if (sel >= 0 && pos / 7 == sel) touchesSelected = true; }
                }
            }
            if (touchesSelected) surfaceSeq.fetch_add (1);
            break;
        }
        default: break;
    }
}

void MidiShipPort::surfaceSend (std::initializer_list<uint8_t> payload)
{
    if (surfaceSrc == 0) return;
    std::vector<uint32_t> words;
    const std::vector<uint8_t> p (payload);
    const size_t size = p.size();
    for (size_t pos = 0; pos < size; pos += 6)
    {
        const size_t n = juce::jmin ((size_t) 6, size - pos);
        const uint32_t st = size <= 6 ? 0 : (pos == 0 ? 1 : (pos + n >= size ? 3 : 2));
        uint8_t b[6] {};
        for (size_t k = 0; k < n; ++k) b[k] = p[pos + k] & 0x7F;
        words.push_back ((0x3u << 28) | (st << 20) | ((uint32_t) n << 16) | ((uint32_t) b[0] << 8) | b[1]);
        words.push_back (((uint32_t) b[2] << 24) | ((uint32_t) b[3] << 16) | ((uint32_t) b[4] << 8) | b[5]);
    }
    midi1::PacketBuf pb;
    if (pb.fill (words.data(), words.size(), 0))
        MIDIReceived ((MIDIEndpointRef) surfaceSrc, pb.list());
}

juce::String MidiShipPort::getSelectedStripName() const
{
    if (haveFullName.load())
    {
        std::lock_guard<std::mutex> g (lock);
        return selectedFullName;
    }
    const int s = selectedStrip.load();
    if (s < 0 || s > 7) return {};
    std::lock_guard<std::mutex> g (lock);
    juce::String name;
    for (int k = 0; k < 7; ++k)
    {
        const char ch = lcdTop[s * 7 + k];
        name += (ch >= 32 && ch < 127) ? juce::String::charToString ((juce::juce_wchar) ch) : juce::String (" ");
    }
    return name.trim();
}

void MidiShipPort::pumpOwnership()
{
    pumpHostPort();
    if (! claimToPost.exchange (false) || notifyPostToken < 0) return;
    const auto o = owner.load();
    if (o == 0 || o == kExternal) return;
    notify_set_state (notifyPostToken, selfToken);
    notify_post (kClaimNotification);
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
        if (preferredName == name)
            return;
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
    for (ItemCount i = 0, n = MIDIGetNumberOfDestinations(); i < n; ++i)
        names.add (endpointName (MIDIGetDestination (i)));
    return names;
}

void MidiShipPort::rescan()
{
    juce::String wanted;
    {
        std::lock_guard<std::mutex> g (lock);
        wanted = preferredName;
    }

    juce::String destName, srcName;
    auto dest = findEndpoint (wanted, [] { return MIDIGetNumberOfDestinations(); },
                              [] (ItemCount i) { return MIDIGetDestination (i); }, destName);
    // The source is found by the name of the chosen destination (a USB device uses the same name for both).
    auto src = findEndpoint (dest != 0 ? destName : wanted, [] { return MIDIGetNumberOfSources(); },
                             [] (ItemCount i) { return MIDIGetSource (i); }, srcName);

    destination.store ((uint32_t) dest, std::memory_order_release);

    if (src != connectedSource)
    {
        if (connectedSource != 0) MIDIPortDisconnectSource ((MIDIPortRef) inPort, (MIDIEndpointRef) connectedSource);
        if (src != 0)             MIDIPortConnectSource ((MIDIPortRef) inPort, src, nullptr);
        connectedSource = (uint32_t) src;
        inputStatus = src != 0 ? 1 : 0;
    }

    if (selectPort != 0)
    {
        // The Cubase script may be bound to any IAC bus: listen to all sources except the device itself
        // and our own virtual ports; only F0 7D 4D 53 50 ... F7 is used from them.
        for (auto s : selectSources) MIDIPortDisconnectSource ((MIDIPortRef) selectPort, (MIDIEndpointRef) s);
        selectSources.clear();
        for (ItemCount i = 0, n = MIDIGetNumberOfSources(); i < n; ++i)
        {
            auto s = MIDIGetSource (i);
            if (s == src || s == (MIDIEndpointRef) surfaceSrc) continue;
            if (endpointName (s).containsIgnoreCase ("MidiShip Link") || isDeviceHostPortName (endpointName (s))) continue;
            if (MIDIPortConnectSource ((MIDIPortRef) selectPort, s, (void*) (uintptr_t) s) == noErr)
                selectSources.push_back ((uint32_t) s);
        }
        selectSource = selectSources.empty() ? 0 : selectSources.front();
    }

    // the device's Host port (firmware with the relay): Cubase uses it, we talk through the device
    juce::String hostName;
    if (src != 0 || dest != 0)
        for (ItemCount i = 0, n = MIDIGetNumberOfSources(); i < n; ++i)
            if (auto nm = endpointName (MIDIGetSource (i)); isDeviceHostPortName (nm)) { hostName = nm; break; }

    std::lock_guard<std::mutex> g (lock);
    connectedName = destName;
    deviceHostName = hostName;
}

void MidiShipPort::handleSelectWords (const uint32_t* words, uint32_t count)
{
    static constexpr uint8_t sizes[16] = { 1,1,1,2,2,4,1,1,2,2,2,3,3,4,4,4 };
    for (uint32_t i = 0; i < count; i += sizes[words[i] >> 28])
    {
        const uint32_t w = words[i];
        if ((w >> 28) != 0x3 || i + 1 >= count) continue;
        const uint32_t st = (w >> 20) & 0xF, n = juce::jmin (6u, (w >> 16) & 0xF);
        const uint8_t b[6] = { (uint8_t) ((w >> 8) & 0x7F), (uint8_t) (w & 0x7F),
                               (uint8_t) ((words[i + 1] >> 24) & 0x7F), (uint8_t) ((words[i + 1] >> 16) & 0x7F),
                               (uint8_t) ((words[i + 1] >> 8) & 0x7F), (uint8_t) (words[i + 1] & 0x7F) };
        if (st == 0 || st == 1) selectSx.clear();
        if (selectSx.size() < 256) selectSx.insert (selectSx.end(), b, b + n);
        if (st != 0 && st != 3) continue;
        const auto& d = selectSx;
        if (isScriptSysEx (d.data(), d.size()))
        {
            // only from the chosen port; remember where the script talks from (Auto)
            const auto from = selectFrom.load(), only = hostOnlySource.load();
            if (only != 0 && from != only) { selectSx.clear(); continue; }
            lastScriptSource = from;
            if (d[3] == 0x48) { surfaceConnected = true; selectSx.clear(); continue; }   // beacon
        }
        if (d.size() >= 7 && d[0] == 0x7D && d[1] == 0x4D && d[2] == 0x53 && d[3] == 0x51 && d[4] < kFeedbackSlots)
        {
            feedbackValue[d[4]] = ((int) d[5] << 7) | d[6];      // HOST_VALUE
            feedbackSeq[d[4]].fetch_add (1);
            selectSx.clear();
            continue;
        }
        if (d.size() >= 4 && d[0] == 0x7D && d[1] == 0x4D && d[2] == 0x53 && d[3] == 0x50)   // SELECTED_TRACK
        {
            // <name 7-bit ASCII> [00 r_hi r_lo g_hi g_lo b_hi b_lo] — colour (nibbles) is optional
            juce::String name;
            size_t k = 4;
            for (; k < d.size() && d[k] != 0; ++k)
                name += juce::String::charToString ((juce::juce_wchar) (d[k] >= 32 ? d[k] : ' '));
            int rgb = -1;
            if (k < d.size() && d.size() - k - 1 >= 6)
            {
                rgb = 0;
                for (size_t q = 0; q < 6; ++q) rgb = (rgb << 4) | (d[k + 1 + q] & 0x0F);
            }
            selectedColour = rgb;
            {
                std::lock_guard<std::mutex> g (lock);
                selectedFullName = name.trim();
            }
            haveFullName = true;
            selectMs = (int64_t) juce::Time::getMillisecondCounter();
            surfaceConnected = true;
            surfaceSeq.fetch_add (1);
        }
        selectSx.clear();
    }
}
