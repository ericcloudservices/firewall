cmake_minimum_required(VERSION 3.22)
project(FireWall VERSION 1.0.1 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # no VC++ redistributable needed

include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.10 GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)
if(APPLE)
  enable_language(OBJCXX)
  set(FORMATS VST3 AU)
else()
  set(FORMATS VST3)
endif()

juce_add_plugin(FireWall
  COMPANY_NAME "FireWall Audio" BUNDLE_ID com.firewall.limiter
  PLUGIN_MANUFACTURER_CODE FrWl PLUGIN_CODE Lim1
  FORMATS ${FORMATS} PRODUCT_NAME "FireWall"
  VST3_CATEGORIES Fx Dynamics Mastering AU_MAIN_TYPE kAudioUnitType_Effect
  COPY_PLUGIN_AFTER_BUILD FALSE)
target_sources(FireWall PRIVATE src/PluginProcessor.cpp src/PluginEditor.cpp)
target_compile_definitions(FireWall PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
if(MSVC)
  target_compile_options(FireWall PRIVATE /O2 /fp:fast /bigobj)
else()
  target_compile_options(FireWall PRIVATE -O3 -ffast-math -fno-finite-math-only)
endif()
target_link_libraries(FireWall PRIVATE juce::juce_audio_utils
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

option(FIREWALL_TOOLS "Build the plugin check / screenshot tool" OFF)
if(FIREWALL_TOOLS)
  juce_add_console_app(PluginCheck)
  target_sources(PluginCheck PRIVATE tests/plugin_check.cpp)
  target_link_libraries(PluginCheck PRIVATE FireWall juce::juce_audio_utils)
endif()
