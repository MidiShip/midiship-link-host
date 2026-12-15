cmake_minimum_required(VERSION 3.22)

set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS (Apple silicon slice is always 11.0+)")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")

if (APPLE)
    project(MIDISHIP_LINK_HOST VERSION 1.2.0 LANGUAGES C CXX OBJCXX)
else()
    project(MIDISHIP_LINK_HOST VERSION 1.2.0 LANGUAGES C CXX)
endif()

set(CMAKE_CXX_STANDARD 17)
# -DMSH_PORTABLE_MIDI=ON: use the portable (Windows) MIDI port on macOS as well, to test it there
option(MSH_PORTABLE_MIDI "Use the JUCE-MIDI device port on macOS too" OFF)
if (APPLE)
    # Any API newer than the deployment target must be guarded: make it an error, not a warning.
    add_compile_options(-Werror=unguarded-availability-new -Werror=unguarded-availability)
    set(MSH_FORMATS AU VST3)
    set(MSH_PORT_SRC Source/MidiShipPort.mm)
    set(MSH_SYS_LIBS "-framework CoreMIDI" "-framework AudioToolbox")
    set(MSH_AU_HOST 1)
    set(MSH_COPY_AFTER_BUILD TRUE)
    if (MSH_PORTABLE_MIDI)
        set(MSH_PORT_SRC Source/MidiShipPortWin.cpp)
        add_compile_definitions(MSH_PORTABLE_MIDI=1)
    endif()
else()
    # Windows: VST3 only, static MSVC runtime (no VC++ redistributable needed)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    if (MSVC)
        add_compile_options(/utf-8 /bigobj)   # sources are UTF-8; JUCE units are large
    endif()
    set(MSH_FORMATS VST3)
    set(MSH_PORT_SRC Source/MidiShipPortWin.cpp)
    set(MSH_SYS_LIBS "")
    set(MSH_AU_HOST 0)
    set(MSH_COPY_AFTER_BUILD FALSE)   # installing into Program Files needs admin: the installer does it
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        9.0.7
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(JUCE)

# MidiShip Link Host: instrument plug-in that hosts an AU/VST3 synth
juce_add_plugin(MidiShipLinkHost
    COMPANY_NAME "MidiShip"
    BUNDLE_ID "com.midiship.linkhost"
    PLUGIN_MANUFACTURER_CODE Mshp
    PLUGIN_CODE Mshh
    FORMATS ${MSH_FORMATS}
    PRODUCT_NAME "MidiShip Link Host"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    VST3_CATEGORIES Instrument Synth
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD ${MSH_COPY_AFTER_BUILD})

target_sources(MidiShipLinkHost PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/DeviceView.cpp
    Source/ShipUi.cpp
    ${MSH_PORT_SRC}
    Source/PluginScanner.cpp
    Source/ReaperHost.cpp
    Source/DawInstrument.cpp
    Source/MidiShipPortCommon.cpp)

# VST3 SDK interfaces (REAPER extension in ReaperHost.cpp)
target_include_directories(MidiShipLinkHost PRIVATE
    ${JUCE_SOURCE_DIR}/modules/juce_audio_processors_headless/format_types/VST3_SDK)

# Debug log (/tmp/midiship-link-host.log): only in Debug builds or with -DMIDISHIP_HOST_DEBUG=ON.
option(MIDISHIP_HOST_DEBUG "Compile in the debug log" OFF)
if (MIDISHIP_HOST_DEBUG)
    set(MSH_DEBUG_DEF MIDISHIP_HOST_DEBUG=1)
else()
    set(MSH_DEBUG_DEF $<$<CONFIG:Debug>:MIDISHIP_HOST_DEBUG=1>)
endif()

target_compile_definitions(MidiShipLinkHost PUBLIC
    ${MSH_DEBUG_DEF}
    JUCE_PLUGINHOST_AU=${MSH_AU_HOST}
    JUCE_PLUGINHOST_VST3=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(MidiShipLinkHost
    PRIVATE
        juce::juce_audio_utils
        ${MSH_SYS_LIBS}
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# "MidiShip Link Host (MIDI FX)": the same plug-in as a Logic MIDI FX (AU aumi), nothing hosted,
# faders/encoder go out as CCs into the instrument's MIDI stream. macOS only (Logic).
if (APPLE)
    juce_add_plugin(MidiShipLinkHostFX
        COMPANY_NAME "MidiShip"
        BUNDLE_ID "com.midiship.linkhost.midifx"
        PLUGIN_MANUFACTURER_CODE Mshp
        PLUGIN_CODE Mshm
        FORMATS AU
        PRODUCT_NAME "MidiShip Link Host (MIDI FX)"
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT TRUE
        NEEDS_MIDI_OUTPUT TRUE
        IS_MIDI_EFFECT TRUE
        AU_MAIN_TYPE kAudioUnitType_MIDIProcessor
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        COPY_PLUGIN_AFTER_BUILD TRUE)
    target_sources(MidiShipLinkHostFX PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/DeviceView.cpp
        Source/ShipUi.cpp
        ${MSH_PORT_SRC}
        Source/PluginScanner.cpp
        Source/ReaperHost.cpp
        Source/DawInstrument.cpp
    Source/MidiShipPortCommon.cpp)
    target_include_directories(MidiShipLinkHostFX PRIVATE
        ${JUCE_SOURCE_DIR}/modules/juce_audio_processors_headless/format_types/VST3_SDK)
    target_compile_definitions(MidiShipLinkHostFX PUBLIC
        ${MSH_DEBUG_DEF}
        MSH_MIDI_FX=1
        JUCE_PLUGINHOST_AU=1
        JUCE_PLUGINHOST_VST3=1
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(MidiShipLinkHostFX
        PRIVATE
            juce::juce_audio_utils
            ${MSH_SYS_LIBS}
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_warning_flags)
endif()

# Console test (not a plug-in): Link Host processor + Apple DLSMusicDevice inside.
#   cmake --build build --config Release --target LinkHostTest && build/LinkHostTest_artefacts/Release/LinkHostTest
juce_add_console_app(LinkHostTest PRODUCT_NAME "LinkHostTest")
target_sources(LinkHostTest PRIVATE
    tests/HostTest.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/DeviceView.cpp
    Source/ShipUi.cpp
    ${MSH_PORT_SRC}
    Source/PluginScanner.cpp
    Source/ReaperHost.cpp
    Source/DawInstrument.cpp
    Source/MidiShipPortCommon.cpp)
target_include_directories(LinkHostTest PRIVATE
    ${JUCE_SOURCE_DIR}/modules/juce_audio_processors_headless/format_types/VST3_SDK)
target_compile_definitions(LinkHostTest PRIVATE
    ${MSH_DEBUG_DEF}
    JUCE_PLUGINHOST_AU=${MSH_AU_HOST}
    JUCE_PLUGINHOST_VST3=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1)
target_link_libraries(LinkHostTest PRIVATE
    juce::juce_audio_utils
    ${MSH_SYS_LIBS}
    juce::juce_recommended_config_flags)

# VST3 scan helper in a separate process (build.sh puts it into the plug-in's Contents/Resources)
juce_add_console_app(LinkHostScanner PRODUCT_NAME "LinkHostScanner")
target_sources(LinkHostScanner PRIVATE Source/ScannerMain.cpp)
target_compile_definitions(LinkHostScanner PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)
target_link_libraries(LinkHostScanner PRIVATE
    juce::juce_audio_processors_headless
    juce::juce_recommended_config_flags)
