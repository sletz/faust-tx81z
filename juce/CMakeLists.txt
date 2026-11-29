# TX81Z as an AU / VST3 / standalone instrument.
# The DSP comes from faust2juce (juce-export writes it to generated/juce/tx81z);
# the editor in Source/ replaces the generic Faust JUCE interface.
cmake_minimum_required(VERSION 3.22)
project(TX81Z VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

set(JUCE_DIR "" CACHE PATH "JUCE 8 checkout; downloaded when empty")
set(TX81Z_EXPORT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../generated/juce/tx81z"
    CACHE PATH "faust2juce output holding FaustPluginProcessor.cpp, effect.h and FaustPresets.h")
option(TX81Z_INSTALL_PLUGINS "Copy the AU and VST3 into ~/Library/Audio/Plug-Ins after each build" OFF)

if(NOT EXISTS "${TX81Z_EXPORT_DIR}/FaustPluginProcessor.cpp")
    message(FATAL_ERROR "No faust2juce export in ${TX81Z_EXPORT_DIR}: run make juce-export first.")
endif()
# The editor plugs in through FAUST_CUSTOM_EDITOR, and the program bank through
# -presets; an export from an older Faust, or without -presets, would silently
# build the generic interface or a plugin without programs.
file(READ "${TX81Z_EXPORT_DIR}/FaustPluginProcessor.cpp" TX81Z_EXPORT)
string(FIND "${TX81Z_EXPORT}" "createFaustEditor" TX81Z_HAS_EDITOR_HOOK)
unset(TX81Z_EXPORT)
if(TX81Z_HAS_EDITOR_HOOK EQUAL -1)
    message(FATAL_ERROR "This faust2juce export does not support FAUST_CUSTOM_EDITOR: "
                        "install Faust from master-dev and run make juce-export again.")
endif()
if(NOT EXISTS "${TX81Z_EXPORT_DIR}/FaustPresets.h")
    message(FATAL_ERROR "No FaustPresets.h in ${TX81Z_EXPORT_DIR}: export with faust2juce -presets.")
endif()

if(JUCE_DIR)
    add_subdirectory("${JUCE_DIR}" JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
                         GIT_TAG 8.0.10 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

execute_process(COMMAND faust --includedir OUTPUT_VARIABLE FAUST_INCLUDE_DIR
                OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

juce_add_plugin(TX81Z
    PRODUCT_NAME "TX81Z"
    COMPANY_NAME "GRAME"
    BUNDLE_ID com.grame.tx81z
    PLUGIN_MANUFACTURER_CODE Grme
    PLUGIN_CODE Tx81
    FORMATS AU VST3 Standalone
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES Instrument Synth
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    COPY_PLUGIN_AFTER_BUILD ${TX81Z_INSTALL_PLUGINS})

# TX81ZProcessor.cpp includes the unmodified FaustPluginProcessor.cpp (see there).
set(TX81Z_SOURCES Source/TX81ZProcessor.cpp Source/TX81ZEditor.cpp)

# The export folder provides effect.h and FaustPresets.h; its JuceLibraryCode
# resolves both "JuceLibraryCode/JuceHeader.h" and "../JuceLibraryCode/JuceHeader.h".
set(TX81Z_INCLUDES Source "${TX81Z_EXPORT_DIR}" "${TX81Z_EXPORT_DIR}/JuceLibraryCode" ${FAUST_INCLUDE_DIR})

# Same definitions as the .jucer written by faust2juce -nvoices 8 -effect auto -midi
# -presets (FAUST_PRESETS: the 16 voices become host programs), plus the header
# that replaces the generic editor.
set(TX81Z_DEFINITIONS
    POLY2 MIDICTRL FAUST_PRESETS NVOICES=8 FAUSTFLOAT=float
    "FAUST_CUSTOM_EDITOR=\"FaustCustomEditor.h\""
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)

target_sources(TX81Z PRIVATE ${TX81Z_SOURCES})
target_include_directories(TX81Z PRIVATE ${TX81Z_INCLUDES})
target_compile_definitions(TX81Z PUBLIC ${TX81Z_DEFINITIONS})

# The generated file inlines the Faust architecture, including the unused
# generic JuceGUI that relies on APIs JUCE 8 deprecates.
set_source_files_properties(Source/TX81ZProcessor.cpp PROPERTIES
    COMPILE_OPTIONS "-Wno-deprecated-declarations;-Wno-unused-parameter;-Wno-shadow")

target_link_libraries(TX81Z
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags)

# Offscreen check (make juce-snapshot): plays a chord through the processor,
# checks programs, MIDI program changes, the sustain pedal and the pitch wheel,
# and renders the editor to PNG. Not part of the default build.
juce_add_console_app(TX81ZSnapshot PRODUCT_NAME "TX81ZSnapshot")
set_target_properties(TX81ZSnapshot PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_sources(TX81ZSnapshot PRIVATE ${TX81Z_SOURCES} tools/Snapshot.cpp)
target_include_directories(TX81ZSnapshot PRIVATE ${TX81Z_INCLUDES})
target_compile_definitions(TX81ZSnapshot PRIVATE
    ${TX81Z_DEFINITIONS}
    JUCE_MODAL_LOOPS_PERMITTED=1 # runDispatchLoopUntil lets timers and async calls run
    JucePlugin_Name="TX81Z" JucePlugin_WantsMidiInput=1 JucePlugin_ProducesMidiOutput=0)
target_link_libraries(TX81ZSnapshot PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
