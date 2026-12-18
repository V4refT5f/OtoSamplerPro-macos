# SPDX-License-Identifier: AGPL-3.0-only
cmake_minimum_required(VERSION 3.25)

if(APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS deployment version")
endif()

project(OtoSamplerPro VERSION 2.25.0 LANGUAGES C CXX)

# CMake 4.x no longer accepts projects that ask for a policy version below 3.5 (some JUCE dependencies do)
if(NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM)
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT: the plugin has no dependency on the VC++ redistributable
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(OTO_COPY_AFTER_BUILD "Copy built plugins to the plugin folder after build" OFF)
option(OTO_BUILD_AU "Build an Audio Unit (AU) plugin on macOS" ON)
option(OTO_BUILD_STANDALONE "Also build a Standalone app (handy for testing without a DAW)" ON)
# 8.0.14 or newer: shallower build tree (Windows MAX_PATH) and Visual Studio 2026 support
set(OTO_JUCE_TAG "8.0.14" CACHE STRING "JUCE git tag to fetch")
# Number of effect slots in the FX page. The host parameter list is fixed when the plugin loads, so the slots are declared up
# front (about 40 host parameters each). Raising it later keeps old projects loading; lowering it drops the settings of the removed slots.
set(OTO_MAX_FX "32" CACHE STRING "Maximum number of effect inserts (1 or more)")

if(WIN32)
    string(LENGTH "${CMAKE_BINARY_DIR}" OTO_BIN_PATH_LEN)
    if(OTO_BIN_PATH_LEN GREATER 40)
        message(WARNING "The build folder path is long (${OTO_BIN_PATH_LEN} characters). The JUCE VST3 helper is built in a very deep folder and can hit the Windows 260 character path limit. Use build.bat (builds in a short folder) or choose a shorter build folder.")
    endif()
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        ${OTO_JUCE_TAG}
    GIT_SHALLOW    ON
)
FetchContent_MakeAvailable(JUCE)

set(OTO_FORMATS VST3)
if(APPLE AND OTO_BUILD_AU)
    list(APPEND OTO_FORMATS AU)
endif()
if(OTO_BUILD_STANDALONE)
    list(APPEND OTO_FORMATS Standalone)
endif()

juce_add_plugin(OtoSamplerPro
    COMPANY_NAME                "Oto Audio"
    PRODUCT_NAME                "Oto Sampler Pro"
    BUNDLE_ID                   "com.otoaudio.otosamplerpro"
    PLUGIN_MANUFACTURER_CODE    Otoa
    PLUGIN_CODE                 Ospr
    FORMATS                     ${OTO_FORMATS}
    IS_SYNTH                    TRUE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES             Instrument Sampler
    AU_MAIN_TYPE                kAudioUnitType_MusicDevice
    COPY_PLUGIN_AFTER_BUILD     ${OTO_COPY_AFTER_BUILD}
)

target_sources(OtoSamplerPro PRIVATE
    Source/Common.h
    Source/Params.h
    Source/Settings.h
    Source/Mod/ModMatrix.h
    Source/OscUnit.h
    Source/OscUnit.cpp
    Source/PluginProcessor.h
    Source/PluginProcessor.cpp
    Source/PluginEditor.h
    Source/PluginEditor.cpp
    Source/Dsp/SampleTypes.h
    Source/Dsp/Adsr.h
    Source/Dsp/Biquad.h
    Source/Dsp/Interp.h
    Source/Dsp/AdditiveTypes.h
    Source/Dsp/Additive.h
    Source/Dsp/Additive.cpp
    Source/Dsp/Fft.h
    Source/Dsp/PitchAnalyzer.h
    Source/Dsp/PitchAnalyzer.cpp
    Source/Dsp/Voice.h
    Source/Dsp/Voice.cpp
    Source/Dsp/Slicer.h
    Source/Dsp/Slicer.cpp
    Source/Dsp/Fx.h
    Source/Media/MfDecode.h
    Source/Media/MfDecode.cpp
    Source/Media/VideoAudio.h
    Source/Edit/EditModel.h
    Source/Edit/EditAnalysis.h
    Source/Edit/EditAnalysis.cpp
    Source/Edit/EditRender.h
    Source/Edit/EditRender.cpp
    Source/Edit/EditSession.h
    Source/Edit/EditSession.cpp
    Source/UI/Theme.h
    Source/UI/Widgets.h
    Source/UI/WaveformView.h
    Source/UI/Panels.h
    Source/UI/OscBar.h
    Source/UI/OscMenu.h
    Source/UI/OscPage.h
    Source/UI/FxPage.h
    Source/UI/WsEditor.h
    Source/UI/VirtualKeyboard.h
    Source/UI/ModHost.h
    Source/UI/ModPanel.h
    Source/UI/EditGraph.h
    Source/UI/EditGraph.cpp
    Source/UI/EditPage.h
)

target_include_directories(OtoSamplerPro PRIVATE Source)

target_compile_definitions(OtoSamplerPro PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_OGGVORBIS=1
    JUCE_STRICT_REFCOUNTEDPOINTER=1
    OTO_MAX_FX=${OTO_MAX_FX}
)

target_compile_options(OtoSamplerPro PRIVATE
    $<$<CXX_COMPILER_ID:MSVC>:/utf-8 /permissive- /MP>
)

# Video files: the sound is decoded with Windows Media Foundation on Windows, AVFoundation on macOS
if(WIN32)
    target_link_libraries(OtoSamplerPro PRIVATE mfplat mfreadwrite mfuuid ole32)
elseif(APPLE)
    target_sources(OtoSamplerPro PRIVATE Source/Media/MacDecode.h Source/Media/MacDecode.mm)
    target_link_libraries(OtoSamplerPro PRIVATE "-framework AVFoundation" "-framework CoreMedia" "-framework Foundation")
endif()

target_link_libraries(OtoSamplerPro
    PRIVATE
        juce::juce_audio_utils
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags
)
