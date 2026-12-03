cmake_minimum_required(VERSION 3.28)

if(APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
    if(NOT CMAKE_OSX_ARCHITECTURES)
        set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Build architecture on Apple")
    endif()
endif()

set(JUSTCOMP_LANGUAGES C CXX)
if(APPLE)
    list(APPEND JUSTCOMP_LANGUAGES OBJC OBJCXX)
endif()
project(justComp VERSION 0.0.1 LANGUAGES ${JUSTCOMP_LANGUAGES})

include(cmake/SuiteSetup.cmake)
include(cmake/SuiteTargets.cmake)


include(cmake/Packaging.cmake)
include(cmake/SuiteSimd.cmake)

option(JUSTCOMP_USE_SIMD_FIR "Use the experimental SIMD linear-phase oversampler when supported" OFF)

set(JUSTCOMP_EIGEN_VERSION 5.0.1)
set(JUSTCOMP_EIGEN_SOURCE_URL "https://gitlab.com/libeigen/eigen/-/archive/${JUSTCOMP_EIGEN_VERSION}/eigen-${JUSTCOMP_EIGEN_VERSION}.tar.gz")
FetchContent_Declare(eigen
    URL "${JUSTCOMP_EIGEN_SOURCE_URL}"
    URL_HASH SHA256=e9c326dc8c05cd1e044c71f30f1b2e34a6161a3b6ecf445d56b53ff1669e3dec
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(eigen)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/Eigen-SOURCE.txt" CONTENT [=[
This build uses Eigen @JUSTCOMP_EIGEN_VERSION@ under the Mozilla Public License 2.0.
The unmodified Eigen source is available at @JUSTCOMP_EIGEN_SOURCE_URL@.
See COPYING.MPL2 and the accompanying third-party notices.
]=] @ONLY)

FetchContent_Declare(rtneural
    URL https://codeload.github.com/jatinchowdhury18/RTNeural/tar.gz/95c3c0f987a6fe903e7eec71e797405dbed7caf7
    URL_HASH SHA256=a602b67b6c33c4f8e7e703e9aec100c26761af017f66c023a01104eb055947e1
    SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(rtneural)

# ---------------------------------------------------------------- core: real-time DSP + analyzer + AI
add_library(justcomp_core STATIC
    src/core/Compressor.cpp
    src/core/FeatureAnalyzer.cpp
    src/core/Analyzer.cpp
    src/core/AiEngine.cpp)
target_include_directories(justcomp_core PUBLIC src/core)
target_include_directories(justcomp_core SYSTEM PRIVATE "${xsimd_SOURCE_DIR}/include")
target_include_directories(justcomp_core SYSTEM PRIVATE "${eigen_SOURCE_DIR}" "${rtneural_SOURCE_DIR}")
target_compile_definitions(justcomp_core PRIVATE EIGEN_MPL2_ONLY RTNEURAL_USE_EIGEN=1 RTNEURAL_DEFAULT_ALIGNMENT=16)
target_include_directories(justcomp_core SYSTEM PRIVATE "$<TARGET_PROPERTY:juce::juce_dsp,INTERFACE_INCLUDE_DIRECTORIES>")
target_compile_definitions(justcomp_core PRIVATE "$<TARGET_PROPERTY:juce::juce_core,INTERFACE_COMPILE_DEFINITIONS>")
target_link_libraries(justcomp_core INTERFACE juce::juce_dsp)
if(JUSTCOMP_USE_SIMD_FIR)
    # Only the inline SIMD API is needed in the core. The plug-in already links the JUCE modules.
    target_compile_definitions(justcomp_core PUBLIC JUSTCOMP_SIMD_FIR_AVAILABLE=1 JUSTCOMP_USE_SIMD_FIR=1)
endif()
if(MSVC)
    target_compile_options(justcomp_core PRIVATE /W4)
else()
    target_compile_options(justcomp_core PRIVATE -Wall -Wextra)
endif()

# ---------------------------------------------------------------- embedded Inter fonts
justcomp_add_fonts(justcomp_fonts)

set(JUSTCOMP_PLUGIN_SOURCES
    src/plugin/PluginProcessor.cpp
    src/plugin/PluginEditor.cpp
    src/plugin/ui/ThemeCore.cpp
    src/plugin/ui/ThemeButtons.cpp
    src/plugin/ui/Theme.cpp
    src/plugin/ui/Widgets.cpp
    src/io/UpdateCheck.cpp)



# ---------------------------------------------------------------- the plug-in (VST3, plus AU on macOS)
set(JUSTCOMP_FORMATS VST3)
if(APPLE)
    list(APPEND JUSTCOMP_FORMATS AU)
endif()

juce_add_plugin(justComp
    COMPANY_NAME "just"               # the family's name in DAWs, shared across the just suite
    BUNDLE_ID "com.justcomp.justcomp"
    PLUGIN_MANUFACTURER_CODE Cvtl     # shared manufacturer code across the just family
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

# Ship the notice alongside the binary, before signing or installing the bundle.
foreach(format IN LISTS JUSTCOMP_FORMATS)
    set(plugin_target "justComp_${format}")
    if(APPLE)
        set(license_dir "$<TARGET_BUNDLE_CONTENT_DIR:${plugin_target}>/Resources")
    else()
        set(license_dir "$<TARGET_FILE_DIR:${plugin_target}>/../Resources")
    endif()
    add_custom_command(TARGET ${plugin_target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${license_dir}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${license_dir}/Eigen"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_BINARY_DIR}/Eigen-SOURCE.txt"
            "${eigen_SOURCE_DIR}/COPYING.MPL2" "${eigen_SOURCE_DIR}/COPYING.README"
            "${eigen_SOURCE_DIR}/COPYING.BSD" "${eigen_SOURCE_DIR}/COPYING.MINPACK"
            "${eigen_SOURCE_DIR}/COPYING.APACHE" "${license_dir}/Eigen/"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${rtneural_SOURCE_DIR}/LICENSE" "${license_dir}/RTNeural-LICENSE.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${xsimd_SOURCE_DIR}/LICENSE" "${license_dir}/xsimd-LICENSE.txt"
        VERBATIM)
endforeach()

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
target_compile_definitions(justcomp_selftest PRIVATE JUCE_USE_CURL=0)
if(NOT MSVC)
    target_compile_options(justcomp_selftest PRIVATE -Wall -Wextra)
endif()

# Opt-in prototype. This target never ships with or changes the plug-in.
add_executable(justcomp_oversampling_bench EXCLUDE_FROM_ALL tools/oversampling_bench.cpp)
target_link_libraries(justcomp_oversampling_bench PRIVATE juce::juce_dsp juce::juce_recommended_config_flags)
target_compile_definitions(justcomp_oversampling_bench PRIVATE JUCE_USE_CURL=0 JUSTCOMP_SIMD_FIR_AVAILABLE=1)

# Real-data training pipeline: stems -> Smart Learn features (CSV), and scoring of the built-in model
set(CSV_BUILD_TESTS OFF)
set(CSV_BUILD_PROGRAMS OFF)
set(CSV_NO_SIMD ON) # Keep the tool usable on x86 hosts without AVX2.
FetchContent_Declare(csv-parser
    URL https://codeload.github.com/vincentlaucsb/csv-parser/tar.gz/refs/tags/v5.6.0
    URL_HASH SHA256=d13c8aaf7c850e0eb0e489e7fd9ccefd3db951e852ef0fc3a097f7528d375850
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(csv-parser)

set(YAML_CPP_BUILD_TOOLS OFF)
set(YAML_CPP_BUILD_CONTRIB OFF)
set(YAML_CPP_BUILD_TESTS OFF)
set(YAML_CPP_INSTALL OFF)
FetchContent_Declare(yaml-cpp
    URL https://codeload.github.com/jbeder/yaml-cpp/tar.gz/refs/tags/yaml-cpp-0.9.0
    URL_HASH SHA256=25cb043240f828a8c51beb830569634bc7ac603978e0f69d6b63558dadefd49a
    EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(yaml-cpp)

include(cmake/SuiteCli.cmake)
add_executable(justcomp_features tools/features.cpp)
target_link_libraries(justcomp_features PRIVATE justcomp_core juce::juce_audio_formats csv yaml-cpp::yaml-cpp CLI11::CLI11)
target_compile_definitions(justcomp_features PRIVATE JUCE_USE_CURL=0)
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
