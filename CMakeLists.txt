cmake_minimum_required(VERSION 3.22)
project(ReferenceChecker VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(external/JUCE)

juce_add_plugin(ReferenceChecker
    COMPANY_NAME "Reference Checker"
    BUNDLE_ID com.referencechecker.plugin
    PLUGIN_MANUFACTURER_CODE Rfck
    PLUGIN_CODE Rcab
    FORMATS VST3 Standalone
    PRODUCT_NAME "Reference Checker"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Analyzer Tools
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

target_sources(ReferenceChecker PRIVATE
    plugin/Source/PluginProcessor.cpp
    plugin/Source/PluginEditor.cpp
    plugin/Source/dsp/LoudnessMeter.cpp
    plugin/Source/dsp/TonalAnalyser.cpp
    plugin/Source/dsp/Analyser.cpp
    plugin/Source/ui/Components.cpp)

if(WIN32)
    target_sources(ReferenceChecker PRIVATE plugin/Source/stream/StreamSource_Windows.cpp)
    target_link_libraries(ReferenceChecker PRIVATE mmdevapi ole32)
else()
    target_sources(ReferenceChecker PRIVATE plugin/Source/stream/StreamSource_Stub.cpp)
endif()

target_include_directories(ReferenceChecker PRIVATE plugin/Source)

target_compile_definitions(ReferenceChecker PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

# DSP unit tests (console app): build\<config>\DspTests_artefacts\<config>\DspTests.exe
juce_add_console_app(DspTests PRODUCT_NAME "DspTests")
target_sources(DspTests PRIVATE
    tests/DspTests.cpp
    plugin/Source/dsp/LoudnessMeter.cpp
    plugin/Source/dsp/TonalAnalyser.cpp
    plugin/Source/dsp/Analyser.cpp)
target_include_directories(DspTests PRIVATE plugin/Source)
target_compile_definitions(DspTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(DspTests PRIVATE juce::juce_dsp juce::juce_audio_basics
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# Renders UI panels to PNG with made-up data: build\<config>\UiSnapshot_artefacts\<config>\UiSnapshot.exe <folder>
juce_add_console_app(UiSnapshot PRODUCT_NAME "UiSnapshot")
target_sources(UiSnapshot PRIVATE
    tests/UiSnapshot.cpp
    plugin/Source/ui/Components.cpp
    plugin/Source/dsp/LoudnessMeter.cpp
    plugin/Source/dsp/TonalAnalyser.cpp
    plugin/Source/dsp/Analyser.cpp)
target_include_directories(UiSnapshot PRIVATE plugin/Source)
target_compile_definitions(UiSnapshot PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(UiSnapshot PRIVATE juce::juce_audio_processors juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

target_link_libraries(ReferenceChecker
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
