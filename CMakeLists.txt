cmake_minimum_required (VERSION 3.22)
project (syntkiestra VERSION 2.2.0 LANGUAGES C CXX)

set (CMAKE_CXX_STANDARD 17)
# static C runtime on Windows: the plugin loads without the Visual C++ redistributable
set (CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set_property (GLOBAL PROPERTY USE_FOLDERS ON)

# JUCE: use a local checkout if given (-DSYNTKIESTRA_JUCE_DIR=...), otherwise fetch the pinned release.
set (SYNTKIESTRA_JUCE_DIR "" CACHE PATH "Path to a local JUCE checkout")
if (SYNTKIESTRA_JUCE_DIR)
    add_subdirectory (${SYNTKIESTRA_JUCE_DIR} JUCE)
else ()
    include (FetchContent)
    FetchContent_Declare (JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.18-security
        GIT_SHALLOW ON)
    FetchContent_MakeAvailable (JUCE)
endif ()

option (SYNTKIESTRA_STANDALONE "Also build the standalone app" ON)
set (SYNTKIESTRA_FORMATS VST3)
if (SYNTKIESTRA_STANDALONE)
    list (APPEND SYNTKIESTRA_FORMATS Standalone)
endif ()

juce_add_plugin (syntkiestra
    COMPANY_NAME "kiwkiwers"
    BUNDLE_ID "com.kiwkiwers.syntkiestra"
    PLUGIN_MANUFACTURER_CODE Kiwk
    PLUGIN_CODE Sktr
    FORMATS ${SYNTKIESTRA_FORMATS}
    PRODUCT_NAME "syntkiestra"
    DESCRIPTION "a synth that breathes like an orchestra"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    NEEDS_WEB_BROWSER TRUE
    NEEDS_WEBVIEW2 TRUE
    VST3_CATEGORIES Instrument Synth
    COPY_PLUGIN_AFTER_BUILD FALSE)

juce_add_binary_data (syntkiestra_ui
    HEADER_NAME BinaryData.h
    NAMESPACE BinaryData
    SOURCES
        ui/index.html
        ${JUCE_SOURCE_DIR}/modules/juce_gui_extra/native/javascript/index.js
        ${JUCE_SOURCE_DIR}/modules/juce_gui_extra/native/javascript/check_native_interop.js)

add_library (syntkiestra_engine STATIC
    Source/engine/Engine.cpp
    Source/engine/Render.cpp
    Source/engine/Params.cpp
    Source/engine/Own.cpp
    Source/engine/Learn.cpp
    third_party/CloudSeedCore/DSP/RandomBuffer.cpp
    third_party/CloudSeedCore/DSP/Biquad.cpp
    third_party/CloudSeedCore/Parameters.cpp)
target_include_directories (syntkiestra_engine PUBLIC Source/engine third_party/CloudSeedCore)
target_compile_definitions (syntkiestra_engine PUBLIC BUFFER_SIZE=64 MAX_STR_SIZE=32 _USE_MATH_DEFINES)
set_target_properties (syntkiestra_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (MSVC)
    target_compile_options (syntkiestra_engine PRIVATE /O2 /fp:fast /W3 /wd4244 /wd4305 /wd4267 /wd4100)
else ()
    target_compile_options (syntkiestra_engine PRIVATE -O2 -Wall -Wno-unused-parameter -Wno-sign-compare)
endif ()

target_sources (syntkiestra PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/Workshop.cpp)

target_compile_definitions (syntkiestra PUBLIC
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
    JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=1)

target_link_libraries (syntkiestra
    PRIVATE
        syntkiestra_engine
        syntkiestra_ui
        juce::juce_audio_utils
        juce::juce_gui_extra
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# offline render test for the engine (no JUCE)
add_executable (syntkiestra_render Tests/render.cpp)
target_link_libraries (syntkiestra_render PRIVATE syntkiestra_engine)

# teaches the engine its own instruments and compares
add_executable (syntkiestra_learn_test Tests/learn.cpp)
target_link_libraries (syntkiestra_learn_test PRIVATE syntkiestra_engine)

# loads the built VST3 like a host would (developer test, not part of the plugin)
option (SYNTKIESTRA_HOST_TEST "Build the VST3 host test" OFF)
if (SYNTKIESTRA_HOST_TEST)
    juce_add_console_app (syntkiestra_host_test PRODUCT_NAME "syntkiestra_host_test")
    target_sources (syntkiestra_host_test PRIVATE Tests/HostTest.cpp)
    target_compile_definitions (syntkiestra_host_test PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
    target_link_libraries (syntkiestra_host_test PRIVATE juce::juce_audio_processors juce::juce_audio_utils juce::juce_recommended_config_flags)
    # saves a taught instrument as text and reads it back
    juce_add_console_app (syntkiestra_workshop_test PRODUCT_NAME "syntkiestra_workshop_test")
    target_sources (syntkiestra_workshop_test PRIVATE Tests/workshop.cpp Source/Workshop.cpp)
    target_include_directories (syntkiestra_workshop_test PRIVATE Source)
    target_compile_definitions (syntkiestra_workshop_test PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JucePlugin_VersionString="test")
    target_link_libraries (syntkiestra_workshop_test PRIVATE syntkiestra_engine juce::juce_audio_processors juce::juce_recommended_config_flags)
endif ()
