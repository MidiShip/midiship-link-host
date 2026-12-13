// Copyright (c) 2026 MidiShip
// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PluginScanner.h"

#if JUCE_MAC
 #include <AudioToolbox/AudioToolbox.h>
#endif

namespace
{
   #if JUCE_MAC
    juce::String osTypeToString (OSType t)
    {
        const char c[5] = { (char) ((t >> 24) & 0xFF), (char) ((t >> 16) & 0xFF), (char) ((t >> 8) & 0xFF), (char) (t & 0xFF), 0 };
        return juce::String::fromUTF8 (c, 4);
    }
   #endif

    bool isSelf (const juce::String& name, const juce::String& manufacturer)
    {
        return name.startsWithIgnoreCase ("MidiShip Link") || (manufacturer == "MidiShip" && name.containsIgnoreCase ("Link"));
    }

    // VST3 is scanned in a separate LinkHostScanner process (Contents/Resources of our bundle):
    // a crashing plug-in takes down the helper, not the DAW. If the helper cannot run (host sandbox),
    // we scan in our own process; then only the dead man's pedal protects us.
    struct OutOfProcessScanner : juce::KnownPluginList::CustomScanner
    {
        juce::File helper;
        juce::CriticalSection lock;
        juce::StringArray crashed;

        bool findPluginTypesFor (juce::AudioPluginFormat& format, juce::OwnedArray<juce::PluginDescription>& result,
                                 const juce::String& file) override
        {
            if (! helper.existsAsFile()) { format.findAllTypesForFile (result, file); return true; }
            const auto tmp = juce::File::createTempFile (".xml");
            juce::ChildProcess cp;
            if (! cp.start (juce::StringArray { helper.getFullPathName(), file, tmp.getFullPathName() }, 0))
            {
                format.findAllTypesForFile (result, file);
                return true;
            }
            for (int waited = 0; cp.isRunning(); waited += 50)
            {
                if (shouldExit()) { cp.kill(); tmp.deleteFile(); return false; }
                if (waited > 60000) break;   // hung
                juce::Thread::sleep (50);
            }
            const bool finished = ! cp.isRunning();
            if (! finished) cp.kill();
            const auto code = finished ? cp.getExitCode() : 9999u;
            bool ok = false;
            if (code == 0)
                if (auto xml = juce::XmlDocument::parse (tmp))
                {
                    for (auto* e : xml->getChildIterator())
                    {
                        auto d = std::make_unique<juce::PluginDescription>();
                        if (d->loadFromXml (*e)) result.add (d.release());
                    }
                    ok = true;
                }
            tmp.deleteFile();
            if (! ok) { const juce::ScopedLock sl (lock); crashed.add (file); }
            return ok;
        }
    };

    juce::File helperFile()
    {
        const auto env = juce::SystemStats::getEnvironmentVariable ("LINKHOST_SCANNER", {});   // tests
        if (env.isNotEmpty()) return juce::File (env);
        // in a plug-in currentExecutableFile = the plug-in binary
        const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
       #if JUCE_MAC
        // .component/.vst3 Contents/MacOS/<binary> -> Contents/Resources/LinkHostScanner
        return exe.getParentDirectory().getParentDirectory().getChildFile ("Resources/LinkHostScanner");
       #else
        // MidiShip Link Host.vst3\Contents\x86_64-win\<dll> -> LinkHostScanner.exe next to it
        return exe.getParentDirectory().getChildFile ("LinkHostScanner.exe");
       #endif
    }

    juce::File pedalFile()   { return PluginScanner::dataDir().getChildFile ("scanning.txt"); }
    juce::File cacheFile()   { return PluginScanner::dataDir().getChildFile ("plugins.xml"); }
}

juce::File PluginScanner::dataDir()
{
    auto d = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                #if JUCE_MAC
                 .getChildFile ("Application Support/MidiShip/LinkHost");   // ~/Library/Application Support
                #else
                 .getChildFile ("MidiShip/LinkHost");                       // %APPDATA%
                #endif
    d.createDirectory();
    return d;
}

PluginScanner::PluginScanner() : juce::Thread ("MidiShip Link Host VST3 scan")
{
    juce::addDefaultFormatsToManager (formatManager);
    load();
    // The previous scan was cut short (the host crashed on a file): blacklist that file
    if (pedalFile().existsAsFile())
    {
        juce::PluginDirectoryScanner::applyBlacklistingsFromDeadMansPedal (list, pedalFile());
        pedalFile().deleteFile();
        save();
    }
}

PluginScanner::~PluginScanner()
{
    stopThread (4000);
    cancelPendingUpdate();
}

void PluginScanner::load()
{
    if (auto xml = juce::XmlDocument::parse (cacheFile()))
    {
        list.recreateFromXml (*xml);
        vst3ScannedOnce = xml->getBoolAttribute ("vst3Scanned", false) || list.getNumTypes() > 0;
    }
}

void PluginScanner::save()
{
    if (auto xml = list.createXml())
    {
        xml->setAttribute ("vst3Scanned", vst3ScannedOnce);
        xml->writeTo (cacheFile());
    }
}

void PluginScanner::clearBlacklist()
{
    list.clearBlacklistedFiles();
    save();
}

juce::String PluginScanner::scanningName() const
{
    const juce::ScopedLock sl (nameLock);
    return currentName;
}

juce::Array<juce::PluginDescription> PluginScanner::enumerateAudioUnitInstruments()
{
    juce::Array<juce::PluginDescription> result;
   #if JUCE_MAC
    AudioComponentDescription want {};
    want.componentType = kAudioUnitType_MusicDevice;   // 'aumu'
    AudioComponent comp = nullptr;
    while ((comp = AudioComponentFindNext (comp, &want)) != nullptr)
    {
        AudioComponentDescription d {};
        if (AudioComponentGetDescription (comp, &d) != noErr) continue;

        juce::String name, manufacturer;
        CFStringRef cf = nullptr;
        if (AudioComponentCopyName (comp, &cf) == noErr && cf != nullptr)
        {
            name = juce::String::fromCFString (cf);
            CFRelease (cf);
        }
        if (name.containsChar (':'))
        {
            manufacturer = name.upToFirstOccurrenceOf (":", false, false).trim();
            name         = name.fromFirstOccurrenceOf (":", false, false).trim();
        }
        if (name.isEmpty()) name = "<Unknown>";
        if (manufacturer.isEmpty()) manufacturer = osTypeToString (d.componentManufacturer);
        if (d.componentManufacturer == 'Mshp' || isSelf (name, manufacturer)) continue;

        juce::PluginDescription p;
        p.name = p.descriptiveName = name;
        p.manufacturerName = manufacturer;
        p.pluginFormatName = "AudioUnit";
        p.category = "Synth";
        p.isInstrument = true;
        // same format as AudioUnitFormatHelpers::createPluginIdentifier in JUCE
        p.fileOrIdentifier = "AudioUnit:Synths/" + osTypeToString (d.componentType) + ","
                           + osTypeToString (d.componentSubType) + "," + osTypeToString (d.componentManufacturer);
        p.uniqueId = p.deprecatedUid = ((int) d.componentType) ^ ((int) d.componentSubType) ^ ((int) d.componentManufacturer);
        p.numInputChannels = 0;
        p.numOutputChannels = 2;
        UInt32 v = 0;
        if (AudioComponentGetVersion (comp, &v) == noErr)
            p.version = juce::String ((int) (v >> 16)) + "." + juce::String ((int) ((v >> 8) & 0xFF)) + "." + juce::String ((int) (v & 0xFF));
        result.add (p);
    }
   #endif
    return result;
}

juce::Array<juce::PluginDescription> PluginScanner::getInstruments()
{
    auto all = enumerateAudioUnitInstruments();
    for (auto& t : list.getTypes())
        if (t.isInstrument && ! isSelf (t.name, t.manufacturerName))
            all.add (t);
    return all;
}

void PluginScanner::startVst3Scan()
{
    if (isThreadRunning()) return;
    progress = 0.0f;
    startThread();
}

void PluginScanner::run()
{
    juce::AudioPluginFormat* vst3 = nullptr;
    for (auto* f : formatManager.getFormats())
        if (f->getName() == "VST3") vst3 = f;
    if (vst3 == nullptr) return;

    const auto paths = vst3->getDefaultLocationsToSearch();
    juce::StringArray files;
    for (auto& f : vst3->searchPathsForPlugins (paths, true, false))
        if (! juce::File (f).getFileName().startsWithIgnoreCase ("MidiShip"))   // never load ourselves
            files.add (f);

    auto custom = std::make_unique<OutOfProcessScanner>();
    auto* oop = custom.get();
    oop->helper = helperFile();
    list.setCustomScanner (std::move (custom));
    juce::PluginDirectoryScanner scanner (list, *vst3, paths, true, pedalFile(), false);
    scanner.setFilesOrIdentifiersToScan (files);
    juce::String name;
    for (;;)
    {
        if (threadShouldExit()) break;
        {
            const juce::ScopedLock sl (nameLock);
            currentName = name;
        }
        if (! scanner.scanNextFile (true, name)) break;
        progress = scanner.getProgress();
        triggerAsyncUpdate();
    }
    pedalFile().deleteFile();
    {
        const juce::ScopedLock sl (oop->lock);
        for (auto& f : oop->crashed) list.addToBlacklist (f);
    }
    list.setCustomScanner (nullptr);
    vst3ScannedOnce = true;
    progress = 1.0f;
    {
        const juce::ScopedLock sl (nameLock);
        currentName = {};
    }
    save();
    triggerAsyncUpdate();
}

void PluginScanner::handleAsyncUpdate()
{
    sendChangeMessage();
}
