cmake_minimum_required(VERSION 3.22)
project(TempoSync VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
option(TEMPOSYNC_CORE_ONLY "Only build dependency-free DSP tests" OFF)
enable_testing()
add_executable(tempo_core_tests Tests/core_tests.cpp)
target_include_directories(tempo_core_tests PRIVATE Source)
# Keep test assertions enabled in Release builds.
if(MSVC)
    target_compile_options(tempo_core_tests PRIVATE /UNDEBUG)
else()
    target_compile_options(tempo_core_tests PRIVATE -UNDEBUG)
endif()
add_test(NAME tempo_core_tests COMMAND tempo_core_tests)
if(TEMPOSYNC_CORE_ONLY)
    return()
endif()

include(FetchContent)
# Alternatively configure with -DFETCHCONTENT_SOURCE_DIR_JUCE=path/to/JUCE.
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.6 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(TempoSync
    COMPANY_NAME "TempoSync"
    BUNDLE_ID com.temposync.beataligner
    PLUGIN_MANUFACTURER_CODE TmSy
    PLUGIN_CODE TsA1
    FORMATS VST3
    PRODUCT_NAME "Tempo.Sync"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)
juce_generate_juce_header(TempoSync)
target_sources(TempoSync PRIVATE Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_compile_definitions(TempoSync PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(TempoSync PRIVATE juce::juce_audio_utils juce::juce_audio_processors
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)
