cmake_minimum_required(VERSION 3.22)
project(StemsCapture VERSION 0.0.1 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(DEFINED JUCE_DIR_LOCAL)
  add_subdirectory(${JUCE_DIR_LOCAL} juce)
else()
  include(FetchContent)
  FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE GIT_TAG 8.0.10 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(juce)
endif()

juce_add_plugin(StemsCapture
  PRODUCT_NAME "Stems Capture"
  COMPANY_NAME "StemsLab"
  PLUGIN_MANUFACTURER_CODE Stlb
  PLUGIN_CODE Stc0
  FORMATS VST3
  VST3_CATEGORIES Fx Tools)

target_sources(StemsCapture PRIVATE Source/Plugin.cpp)
target_compile_definitions(StemsCapture PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(StemsCapture PRIVATE juce::juce_audio_utils
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
