cmake_minimum_required(VERSION 3.22)

set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS (Apple silicon slice is always 11.0+)")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")

project(MIDISHIP_LINK_HOST VERSION 1.0.1 LANGUAGES C CXX OBJCXX)

set(CMAKE_CXX_STANDARD 17)
# Any API newer than the deployment target must be guarded: make it an error, not a warning.
add_compile_options(-Werror=unguarded-availability-new -Werror=unguarded-availability)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        9.0.7
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(JUCE)

# MidiShip Link Host: плагин-инструмент, внутри которого загружается AU/VST3-синт
juce_add_plugin(MidiShipLinkHost
    COMPANY_NAME "MidiShip"
    BUNDLE_ID "com.midiship.linkhost"
    PLUGIN_MANUFACTURER_CODE Mshp
    PLUGIN_CODE Mshh
    FORMATS AU VST3
    PRODUCT_NAME "MidiShip Link Host"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    VST3_CATEGORIES Instrument Synth
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD TRUE)

target_sources(MidiShipLinkHost PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/DeviceView.cpp
    Source/ShipUi.cpp
    Source/MidiShipPort.mm
    Source/PluginScanner.mm
    Source/ReaperHost.cpp)

# интерфейсы VST3 SDK (расширение REAPER в ReaperHost.cpp)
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
    JUCE_PLUGINHOST_AU=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(MidiShipLinkHost
    PRIVATE
        juce::juce_audio_utils
        "-framework CoreMIDI"
        "-framework AudioToolbox"
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# Автотест (не плагин): процессор Link Host + Apple DLSMusicDevice внутри.
#   cmake --build build --config Release --target LinkHostTest && build/LinkHostTest_artefacts/Release/LinkHostTest
juce_add_console_app(LinkHostTest PRODUCT_NAME "LinkHostTest")
target_sources(LinkHostTest PRIVATE
    tests/HostTest.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/DeviceView.cpp
    Source/ShipUi.cpp
    Source/MidiShipPort.mm
    Source/PluginScanner.mm
    Source/ReaperHost.cpp)
target_include_directories(LinkHostTest PRIVATE
    ${JUCE_SOURCE_DIR}/modules/juce_audio_processors_headless/format_types/VST3_SDK)
target_compile_definitions(LinkHostTest PRIVATE
    ${MSH_DEBUG_DEF}
    JUCE_PLUGINHOST_AU=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1)
target_link_libraries(LinkHostTest PRIVATE
    juce::juce_audio_utils
    "-framework CoreMIDI"
    "-framework AudioToolbox"
    juce::juce_recommended_config_flags)

# Помощник сканирования VST3 в отдельном процессе (кладётся в Contents/Resources плагина скриптом build.sh)
juce_add_console_app(LinkHostScanner PRODUCT_NAME "LinkHostScanner")
target_sources(LinkHostScanner PRIVATE Source/ScannerMain.cpp)
target_compile_definitions(LinkHostScanner PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)
target_link_libraries(LinkHostScanner PRIVATE
    juce::juce_audio_processors_headless
    juce::juce_recommended_config_flags)
