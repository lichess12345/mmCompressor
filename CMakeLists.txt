cmake_minimum_required(VERSION 3.22)
project(MultiModeKompressor VERSION 1.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(MSVC)
    add_compile_options(/Oi /Ot)
endif()

# JUCE: -DJUCE_DIR=..., else ./JUCE, else the JUCE of the sister plugin EasyAudio (formerly Clarity-XL) next to it
if(NOT DEFINED JUCE_DIR)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
        set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/JUCE")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../EasyAudio/JUCE/CMakeLists.txt")
        set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../EasyAudio/JUCE")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../Clarity-XL/JUCE/CMakeLists.txt")
        set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../Clarity-XL/JUCE")
    else()
        message(FATAL_ERROR "JUCE 8 nicht gefunden. JUCE nach ./JUCE klonen oder -DJUCE_DIR setzen.")
    endif()
endif()
add_subdirectory(${JUCE_DIR} juce_build)

set(MMC_DSP_SOURCES
    Source/GainComputer.cpp
    Source/Detector.cpp
    Source/CompressorModels.cpp
    Source/SidechainEQ.cpp
    Source/StereoProcessor.cpp
    Source/OversamplingStage.cpp
    Source/AutoGain.cpp
    Source/MultiModeCompressorDSP.cpp
)
set(MMC_PLUGIN_SOURCES
    Source/CompressorParameters.cpp
    Source/Presets.cpp
    Source/PluginProcessor.cpp
    Source/StudioLookAndFeel.cpp
    Source/GuiComponents.cpp
    Source/PluginEditor.cpp
)

juce_add_plugin(MultiModeKompressor
    COMPANY_NAME "EasyAudio"
    PRODUCT_NAME "mmCompressor"
    PLUGIN_MANUFACTURER_CODE Clrt
    PLUGIN_CODE Kmmc
    FORMATS VST3 Standalone
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Dynamics
)

target_sources(MultiModeKompressor PRIVATE ${MMC_DSP_SOURCES} ${MMC_PLUGIN_SOURCES})

target_compile_definitions(MultiModeKompressor PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
)

target_link_libraries(MultiModeKompressor
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

# Tests: DSP-Formeln, Grenzfälle, Latenz, Diff-Nulltest, Realtime-Allokationen, State-Roundtrip, GUI-Snapshot
option(MMC_BUILD_TESTS "Testprogramm bauen" OFF)
if(MMC_BUILD_TESTS)
    juce_add_console_app(MMCTests PRODUCT_NAME "MMCTests")
    target_sources(MMCTests PRIVATE ${MMC_DSP_SOURCES} ${MMC_PLUGIN_SOURCES} Tests/TestMain.cpp)
    target_include_directories(MMCTests PRIVATE Source)
    target_compile_definitions(MMCTests PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(MMCTests PRIVATE juce::juce_audio_utils juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags)
endif()
