cmake_minimum_required(VERSION 3.28)

set(JUSTCOMP_LANGUAGES C CXX)
if(APPLE)
    list(APPEND JUSTCOMP_LANGUAGES OBJC OBJCXX)
endif()
project(justComp VERSION 0.0.1 LANGUAGES ${JUSTCOMP_LANGUAGES})

if(WIN32)
    add_compile_definitions(NOMINMAX)
endif()
if(MSVC)
    add_compile_options(/utf-8) # sources are UTF-8 (the UI's symbols); MSVC otherwise reads them as the system code page
endif()

# Link the Visual C++ runtime in, so a fresh Windows needs no Redistributable (as in justStem).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Export only the plug-in entry points (JUCE marks them explicitly). Without this the binary exports thousands
# of JUCE symbols, and in a JUCE-based host (or next to other JUCE plug-ins) dyld can bind them to the other
# copy of JUCE and crash.
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_OBJC_VISIBILITY_PRESET hidden)
set(CMAKE_OBJCXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
    set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Target architecture")
endif()

include(FetchContent)
# JUCE 8.0.15 (pinned SHA-256, matching sibling project justStem).
FetchContent_Declare(JUCE
    URL https://github.com/juce-framework/JUCE/archive/refs/tags/8.0.15.tar.gz
    URL_HASH SHA256=0eafd736286c6e7bb6958d79fce18d42cb654b8e231890d327b7cece379bd156
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(JUCE)

include(cmake/Packaging.cmake)

# ---------------------------------------------------------------- core: real-time DSP + analyzer + AI (no JUCE)
add_library(justcomp_core STATIC
    src/core/Compressor.cpp
    src/core/Analyzer.cpp
    src/core/AiEngine.cpp)
target_include_directories(justcomp_core PUBLIC src/core)
if(MSVC)
    target_compile_options(justcomp_core PRIVATE /W4)
else()
    target_compile_options(justcomp_core PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------- embedded Inter fonts
juce_add_binary_data(justcomp_fonts SOURCES
    resources/fonts/Inter-ExtraLight.ttf
    resources/fonts/Inter-Light.ttf
    resources/fonts/Inter-Regular.ttf
    resources/fonts/Inter-SemiBold.ttf)

set(JUSTCOMP_PLUGIN_SOURCES
    src/plugin/PluginProcessor.cpp
    src/plugin/PluginEditor.cpp
    src/plugin/ui/ThemeCore.cpp
    src/plugin/ui/ThemeButtons.cpp
    src/plugin/ui/Theme.cpp
    src/plugin/ui/Widgets.cpp
    src/io/UpdateCheck.cpp)

function(justcomp_juce_settings target scope)
    target_compile_definitions(${target} ${scope}
        JUCE_WEB_BROWSER=0
        JUSTCOMP_VERSION="${PROJECT_VERSION}")
    target_link_libraries(${target} PRIVATE
        justcomp_core
        ${ARGN})
endfunction()

# ---------------------------------------------------------------- the plug-in (VST3, plus AU on macOS)
set(JUSTCOMP_FORMATS VST3)
if(APPLE)
    list(APPEND JUSTCOMP_FORMATS AU)
endif()

juce_add_plugin(justComp
    COMPANY_NAME "just"               # the family's name in DAWs, shared with justStem
    BUNDLE_ID "com.justcomp.justcomp"
    PLUGIN_MANUFACTURER_CODE Cvtl     # justStem's manufacturer code: one company, one code
    PLUGIN_CODE Jc01
    FORMATS ${JUSTCOMP_FORMATS}
    PRODUCT_NAME "justComp"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE
    NEEDS_CURL TRUE  # Linux: the once-a-day update check (JUCE sets JUCE_USE_CURL from this)
    VST3_CATEGORIES Fx Dynamics
    AU_MAIN_TYPE kAudioUnitType_MusicEffect)

target_sources(justComp PRIVATE ${JUSTCOMP_PLUGIN_SOURCES})
justcomp_juce_settings(justComp PUBLIC juce::juce_audio_utils juce::juce_dsp)
target_compile_definitions(justComp PUBLIC JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(justComp PRIVATE justcomp_fonts)
target_link_libraries(justComp PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags)

option(JUSTCOMP_INSTALL_PLUGINS "Install built plug-ins into the user's plug-in folders after building" ON)
set(justcomp_install OFF)
if(JUSTCOMP_INSTALL_PLUGINS AND DEFINED ENV{HOME} AND NOT "$ENV{HOME}" STREQUAL "")
    set(justcomp_install ON)
endif()

if(APPLE AND justcomp_install)
    justcomp_package(justComp_VST3 INSTALL_DIR "$ENV{HOME}/Library/Audio/Plug-Ins/VST3")
    justcomp_package(justComp_AU INSTALL_DIR "$ENV{HOME}/Library/Audio/Plug-Ins/Components")
elseif(APPLE)
    justcomp_package(justComp_VST3)
    justcomp_package(justComp_AU)
elseif(WIN32 OR NOT justcomp_install)
    justcomp_package(justComp_VST3)
else()
    justcomp_package(justComp_VST3 INSTALL_DIR "$ENV{HOME}/.vst3")
endif()

# ---------------------------------------------------------------- developer tests
add_executable(justcomp_selftest tools/selftest.cpp)
target_link_libraries(justcomp_selftest PRIVATE justcomp_core)
if(NOT MSVC)
    target_compile_options(justcomp_selftest PRIVATE -Wall -Wextra)
endif()

# Real-data training pipeline: stems -> Smart Learn features (CSV), and scoring of the built-in model
add_executable(justcomp_features tools/features.cpp)
target_link_libraries(justcomp_features PRIVATE justcomp_core)
if(NOT MSVC)
    target_compile_options(justcomp_features PRIVATE -Wall -Wextra)
endif()

juce_add_console_app(justcomp_uitest PRODUCT_NAME "justcomp_uitest" NEEDS_CURL TRUE)
target_sources(justcomp_uitest PRIVATE tools/uitest.cpp ${JUSTCOMP_PLUGIN_SOURCES})
justcomp_juce_settings(justcomp_uitest PRIVATE juce::juce_audio_utils juce::juce_dsp)
target_compile_definitions(justcomp_uitest PRIVATE
    JUCE_MODAL_LOOPS_PERMITTED=1
    JucePlugin_Name="justComp"
    JucePlugin_Build_Standalone=0)
target_link_libraries(justcomp_uitest PRIVATE justcomp_fonts juce::juce_recommended_config_flags)

# Host-level checks against the INSTALLED plug-ins (VST3 + AU) through JUCE's real plug-in hosting.
juce_add_console_app(justcomp_host_test PRODUCT_NAME "justcomp_host_test")
target_sources(justcomp_host_test PRIVATE tools/host_test.cpp)
target_compile_definitions(justcomp_host_test PRIVATE
    HOST_TEST_PLUGIN="justComp"
    HOST_TEST_AU_ID="AudioUnit:Effects/aumf,Jc01,Cvtl"
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1
    JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_AU=$<BOOL:${APPLE}>)
target_link_libraries(justcomp_host_test PRIVATE
    juce::juce_audio_processors
    juce::juce_gui_basics
    juce::juce_recommended_config_flags)
if(APPLE)
    target_link_libraries(justcomp_host_test PRIVATE "-framework CoreAudioKit") # AU generic views
endif()
