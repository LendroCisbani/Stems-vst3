cmake_minimum_required(VERSION 3.22)
project(StemsLab VERSION 0.1.0 LANGUAGES C CXX)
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

set(ORT_DIR "" CACHE PATH "Carpeta del paquete oficial de ONNX Runtime")

juce_add_console_app(stems-engine PRODUCT_NAME "stems-engine")
target_sources(stems-engine PRIVATE engine/Main.cpp)
target_compile_definitions(stems-engine PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_include_directories(stems-engine PRIVATE ${ORT_DIR}/include)
find_library(ORT_LIB onnxruntime PATHS ${ORT_DIR}/lib REQUIRED NO_DEFAULT_PATH)
target_link_libraries(stems-engine PRIVATE juce::juce_audio_formats ${ORT_LIB}
  PUBLIC juce::juce_recommended_config_flags)

juce_add_plugin(StemsLab
  PRODUCT_NAME "StemsLab"
  COMPANY_NAME "StemsLab"
  PLUGIN_MANUFACTURER_CODE Stlb
  PLUGIN_CODE Stl1
  FORMATS VST3
  VST3_CATEGORIES Fx Tools)
target_sources(StemsLab PRIVATE Source/Plugin.cpp)
target_compile_definitions(StemsLab PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_MODAL_LOOPS_PERMITTED=0 JUCE_USE_MP3AUDIOFORMAT=1)
target_link_libraries(StemsLab PRIVATE juce::juce_audio_utils
  PUBLIC juce::juce_recommended_config_flags)

option(STEMS_TESTS "Compilar la prueba del plugin" OFF)
if(STEMS_TESTS)
  add_executable(plugin-test tests/PluginTest.cpp)
  target_link_libraries(plugin-test PRIVATE StemsLab)
  target_include_directories(plugin-test PRIVATE $<TARGET_PROPERTY:StemsLab,INCLUDE_DIRECTORIES>)
  target_compile_definitions(plugin-test PRIVATE $<TARGET_PROPERTY:StemsLab,COMPILE_DEFINITIONS>)
endif()
