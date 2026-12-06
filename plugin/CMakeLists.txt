cmake_minimum_required(VERSION 3.22)

# RoboSlam plugin: the vocoder + carrier synth from ../core with the web app's
# interface (../index.html) shown in a native WebView.
#   - AU (music effect) / VST3 / Standalone on macOS
#   - VST3 / Standalone on Windows (WebView2, statically linked)
#   - AUv3 / Standalone on iOS and iPadOS (AUM, Loopy Pro, GarageBand)
#
# Voice = the main audio input. Carrier = the built-in synth (MIDI), the
# sidechain input, or both.
#
# macOS:   cmake -S plugin -B build -G Xcode && cmake --build build --config Release
# Windows: cmake -S plugin -B build -A x64 -DJUCE_WEBVIEW2_PACKAGE_LOCATION=<nuget dir>
# iOS:     cmake -S plugin -B build-ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS \
#                -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 -DROBOSLAM_TEAM_ID=YOURTEAMID

project(RoboSlam VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)

set(ROBOSLAM_TEAM_ID "" CACHE STRING "Apple development team ID for iOS signing")

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(RS_FORMATS AUv3 Standalone)
elseif(APPLE)
    set(RS_FORMATS AU VST3 Standalone)
else()
    set(RS_FORMATS VST3 Standalone)
endif()

juce_add_plugin(RoboSlam
    PRODUCT_NAME "RoboSlam"
    COMPANY_NAME "raymalonemac"
    BUNDLE_ID com.raymalonemac.roboslam
    PLUGIN_MANUFACTURER_CODE Rmal
    PLUGIN_CODE Rbsl
    FORMATS ${RS_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    AU_MAIN_TYPE kAudioUnitType_MusicEffect
    VST3_CATEGORIES Fx
    NEEDS_WEBVIEW2 TRUE
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "RoboSlam uses your microphone as the voice of the vocoder."
    IPHONE_SCREEN_ORIENTATIONS UIInterfaceOrientationPortrait
    IPAD_SCREEN_ORIENTATIONS UIInterfaceOrientationPortrait UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight
    COPY_PLUGIN_AFTER_BUILD FALSE)

# The interface is the same single-file web app as the website.
juce_add_binary_data(RoboSlamData SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../index.html)

set(CORE ${CMAKE_CURRENT_SOURCE_DIR}/../core)
target_sources(RoboSlam PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    ${CORE}/roboslam.cc
    ${CORE}/synth.cc)
target_include_directories(RoboSlam PRIVATE ${CORE})

target_compile_definitions(RoboSlam PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING=1
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    _USE_MATH_DEFINES)

target_link_libraries(RoboSlam
    PRIVATE RoboSlamData juce::juce_audio_utils juce::juce_gui_extra
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)

if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND ROBOSLAM_TEAM_ID)
    set_target_properties(RoboSlam RoboSlam_AUv3 RoboSlam_Standalone PROPERTIES
        XCODE_ATTRIBUTE_DEVELOPMENT_TEAM ${ROBOSLAM_TEAM_ID}
        XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic)
endif()
