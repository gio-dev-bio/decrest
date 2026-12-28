cmake_minimum_required(VERSION 3.22)

set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Oldest supported macOS")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal Binary")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

project(Decrest VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 9.0.7
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(Decrest
    COMPANY_NAME "Guy_BioRg"
    BUNDLE_ID audio.guybiorg.decrest
    PLUGIN_MANUFACTURER_CODE Gbio
    PLUGIN_CODE Dcr1
    FORMATS VST3
    PRODUCT_NAME "Decrest"
    VST3_CATEGORIES Fx Mastering Dynamics
    COPY_PLUGIN_AFTER_BUILD OFF)

target_sources(Decrest PRIVATE src/PluginProcessor.cpp src/PluginEditor.cpp)

# The panel images are rendered from design/panel.html by design/export.js.
juce_add_binary_data(DecrestAssets SOURCES
    assets/panel.jpg assets/knob_body.png assets/knob_top.png assets/knob_mark.png
    assets/selector.png assets/toggle.png assets/lamp.png assets/mode_clean.png assets/mode_punch.png assets/button.png
    assets/power_in.png assets/power_bypass.png assets/Jost-Medium.ttf)
set_target_properties(DecrestAssets PROPERTIES POSITION_INDEPENDENT_CODE TRUE)
target_compile_definitions(Decrest PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(Decrest
    PRIVATE DecrestAssets juce::juce_audio_processors juce::juce_dsp juce::juce_gui_basics
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags
           juce::juce_recommended_warning_flags)

# How the panel reaches the screen on a Mac:
#   Metal         only the parts that changed are drawn, the GPU puts the window together
#   OpenGL        the GPU does the drawing as well
#   CoreGraphics  JUCE's default, which redraws one box around all that changed: nearly the whole panel
set(DECREST_GRAPHICS "Metal" CACHE STRING "Metal, OpenGL or CoreGraphics")
if(DECREST_GRAPHICS STREQUAL "Metal")
    target_compile_definitions(Decrest PUBLIC JUCE_COREGRAPHICS_RENDER_WITH_MULTIPLE_PAINT_CALLS=1)
elseif(DECREST_GRAPHICS STREQUAL "OpenGL")
    target_compile_definitions(Decrest PUBLIC DECREST_OPENGL=1)
    target_link_libraries(Decrest PRIVATE juce::juce_opengl)
endif()

# Measures what the open window costs. Not part of the normal build: --target PanelBenchmark
juce_add_console_app(PanelBenchmark PRODUCT_NAME "PanelBenchmark")
set_target_properties(PanelBenchmark PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_sources(PanelBenchmark PRIVATE tests/PanelBenchmark.cpp)
target_include_directories(PanelBenchmark PRIVATE $<TARGET_PROPERTY:Decrest,INCLUDE_DIRECTORIES>)
target_link_libraries(PanelBenchmark PRIVATE Decrest)

enable_testing()
juce_add_console_app(DecrestTests PRODUCT_NAME "DecrestTests")
target_sources(DecrestTests PRIVATE tests/EngineTests.cpp)
target_compile_definitions(DecrestTests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(DecrestTests
    PRIVATE juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags)
foreach(group 44100 48000 96000 192000 behaviour)
    add_test(NAME engine-${group} COMMAND DecrestTests ${group})
endforeach()
