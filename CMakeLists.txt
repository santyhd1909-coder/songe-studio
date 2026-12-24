cmake_minimum_required(VERSION 3.22)
project(SongeStudio VERSION 0.2.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13")
if(MSVC)
    add_compile_options(/utf-8)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # sin redistribuibles
endif()

if(DEFINED JUCE_DIR_LOCAL)
    add_subdirectory(${JUCE_DIR_LOCAL} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(SongeStudio
    COMPANY_NAME "Songe"
    PLUGIN_MANUFACTURER_CODE Sng1
    PLUGIN_CODE SgSt
    FORMATS VST3 Standalone
    NEEDS_MIDI_INPUT TRUE
    PRODUCT_NAME "SONGE STUDIO"
    VST3_CATEGORIES Fx
    MICROPHONE_PERMISSION_ENABLED TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE)

juce_add_binary_data(SongeAssets SOURCES Assets/logo.png)

target_sources(SongeStudio PRIVATE Source/Processor.cpp Source/Editor.cpp)
target_compile_definitions(SongeStudio PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(SongeStudio
    PRIVATE SongeAssets juce::juce_audio_utils juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

option(SONGE_TESTS "Build tests" OFF)
if(SONGE_TESTS)
    target_compile_definitions(SongeStudio PUBLIC JUCE_MODAL_LOOPS_PERMITTED=1)
    juce_add_console_app(SongeTests)
    target_sources(SongeTests PRIVATE Tests/Tests.cpp)
    target_include_directories(SongeTests PRIVATE Source)
    target_link_libraries(SongeTests PRIVATE SongeStudio juce::juce_recommended_config_flags)
    target_compile_definitions(SongeTests PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 $<TARGET_PROPERTY:SongeStudio,COMPILE_DEFINITIONS>)
    target_include_directories(SongeTests PRIVATE $<TARGET_PROPERTY:SongeStudio,INCLUDE_DIRECTORIES>)
endif()
