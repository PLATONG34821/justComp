cmake_minimum_required(VERSION 3.28)
include(cmake/SuitePlatform.cmake)
project(justComp VERSION 0.0.2 LANGUAGES ${SUITE_LANGUAGES})

include(cmake/SuiteSetup.cmake)
include(cmake/SuitePackaging.cmake)
include(cmake/SuiteTargets.cmake)
include(cmake/SuiteCore.cmake)
include(cmake/SuiteCli.cmake)

FetchContent_Declare(rtneural
    URL https://codeload.github.com/jatinchowdhury18/RTNeural/tar.gz/95c3c0f987a6fe903e7eec71e797405dbed7caf7
    URL_HASH SHA256=a602b67b6c33c4f8e7e703e9aec100c26761af017f66c023a01104eb055947e1
    SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(rtneural)
justcomp_license("${rtneural_SOURCE_DIR}/LICENSE" RTNeural-LICENSE.txt)

# ---------------------------------------------------------------- core: real-time DSP + analyzer + AI
justcomp_add_core(
    src/core/Compressor.cpp
    src/core/CompressorSetup.cpp
    src/core/SidechainEq.cpp
    src/core/FeatureAnalyzer.cpp
    src/core/Analyzer.cpp
    src/core/AiEngine.cpp)
target_include_directories(justcomp_core SYSTEM PRIVATE "${rtneural_SOURCE_DIR}")
target_compile_definitions(justcomp_core PRIVATE RTNEURAL_USE_EIGEN=1 RTNEURAL_DEFAULT_ALIGNMENT=16)
option(JUSTCOMP_USE_SIMD_FIR "Use the SIMD linear-phase oversampler when supported" ON)
if(JUSTCOMP_USE_SIMD_FIR)
    # Only the inline SIMD API is needed in the core. The plug-in already links the JUCE modules.
    target_compile_definitions(justcomp_core PUBLIC JUSTCOMP_SIMD_FIR_AVAILABLE=1 JUSTCOMP_USE_SIMD_FIR=1)
endif()

# ---------------------------------------------------------------- the plug-in (VST3, plus AU on macOS)
set(JUSTCOMP_PLUGIN_SOURCES
    src/plugin/PluginProcessor.cpp
    src/plugin/ParameterLayout.cpp
    src/plugin/SmartLearn.cpp
    src/plugin/ReferenceMatch.cpp
    src/plugin/ProcessorState.cpp
    src/plugin/Presets.cpp
    src/plugin/Telemetry.cpp
    src/plugin/PluginEditor.cpp
    src/plugin/ui/EditorHeader.cpp
    src/plugin/ui/LearnPanel.cpp
    src/plugin/ui/ThemeCore.cpp
    src/plugin/ui/ThemeButtons.cpp
    src/plugin/ui/Gauge.cpp
    src/plugin/ui/ParameterWidgets.cpp
    src/plugin/ui/Theme.cpp
    src/plugin/ui/Widgets.cpp
    src/io/UpdateCheck.cpp)
set(JUSTCOMP_PLUGIN_MODULES juce::juce_audio_utils juce::juce_dsp)
justcomp_add_plugin(
    CODE Jc01
    AU_TYPE kAudioUnitType_MusicEffect # takes MIDI
    VST3_CATEGORIES Fx Dynamics
    MIDI_INPUT
    SOURCES ${JUSTCOMP_PLUGIN_SOURCES}
    MODULES ${JUSTCOMP_PLUGIN_MODULES})

# ---------------------------------------------------------------- developer tests and tools
justcomp_add_tool(justcomp_selftest tools/selftest.cpp)
target_sources(justcomp_selftest PRIVATE
    tools/selftest/Dynamics.cpp
    tools/selftest/Learning.cpp
    tools/selftest/Modes.cpp
    tools/selftest/ProcessingChecks.cpp
    tools/selftest/Regressions.cpp)
justcomp_add_uitest(SOURCES ${JUSTCOMP_PLUGIN_SOURCES} MODULES ${JUSTCOMP_PLUGIN_MODULES})
justcomp_add_host_test(justcomp_host_test AU_ID aumf,Jc01,Cvtl SOURCES tools/host_test.cpp)

# Real-data training pipeline: stems -> Smart Learn features (CSV), and scoring of the built-in model.
set(YAML_CPP_BUILD_TOOLS OFF)
set(YAML_CPP_BUILD_CONTRIB OFF)
set(YAML_CPP_BUILD_TESTS OFF)
set(YAML_CPP_INSTALL OFF)
FetchContent_Declare(yaml-cpp
    URL https://codeload.github.com/jbeder/yaml-cpp/tar.gz/refs/tags/yaml-cpp-0.9.0
    URL_HASH SHA256=25cb043240f828a8c51beb830569634bc7ac603978e0f69d6b63558dadefd49a
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(yaml-cpp)
justcomp_add_tool(justcomp_features tools/features.cpp juce::juce_audio_formats csv yaml-cpp::yaml-cpp CLI11::CLI11)
