# MANNA DSP core: framework-free C++17 library + tests + benchmark.
# The JUCE 8 plugin target (VST3/AU/Standalone) is added in the plugin phase
# on top of the shared 316 core; this library has no JUCE dependency.
cmake_minimum_required(VERSION 3.20)
project(Manna VERSION 0.11.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
option(MANNA_SANITIZE "Build with sanitizers (address,undefined or thread)" "")

add_library(manna_core STATIC
  src/EnvelopeLUT.cpp src/TriggerDetector.cpp src/MannaEngine.cpp src/Presets.cpp src/Shapes.cpp src/GatePatterns.cpp)
target_include_directories(manna_core PUBLIC src)
if(MSVC)
  target_compile_options(manna_core PRIVATE /W4)
else()
  target_compile_options(manna_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion -Werror)
endif()

add_executable(manna_tests tests/test_main.cpp)
target_link_libraries(manna_tests PRIVATE manna_core)
find_package(Threads REQUIRED)
target_link_libraries(manna_tests PRIVATE Threads::Threads)
add_executable(manna_bench bench/bench.cpp)
target_link_libraries(manna_bench PRIVATE manna_core)

if(MANNA_SANITIZE)
  foreach(t manna_core manna_tests manna_bench)
    target_compile_options(${t} PRIVATE -fsanitize=${MANNA_SANITIZE} -fno-omit-frame-pointer)
    target_link_options(${t} PRIVATE -fsanitize=${MANNA_SANITIZE})
  endforeach()
endif()

enable_testing()
add_test(NAME manna_tests COMMAND manna_tests)

# ---------------------------------------------------------------------------
# MANNA plugin (JUCE 8): VST3 everywhere, AU on macOS, plus the PluginCheck tool.
#   cmake -B build-plugin -DMANNA_PLUGIN=ON [-DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE]
option(MANNA_PLUGIN "Build the JUCE plugin" OFF)
if(MANNA_PLUGIN)
  include(FetchContent)
  FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.12 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(JUCE)
  if(APPLE)
    set(MANNA_FORMATS VST3 AU)
  else()
    set(MANNA_FORMATS VST3)
  endif()
  juce_add_plugin(Manna
    COMPANY_NAME "316"
    BUNDLE_ID com.threesixteen.manna
    PLUGIN_MANUFACTURER_CODE Ts16
    PLUGIN_CODE Mna1
    FORMATS ${MANNA_FORMATS}
    PRODUCT_NAME "MANNA"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Dynamics
    AU_MAIN_TYPE kAudioUnitType_MusicEffect)
  juce_add_binary_data(MannaAssets SOURCES plugin/art/bg_expanded.jpg plugin/art/bg_compact.jpg
    plugin/fonts/Cinzel-SemiBold.ttf plugin/fonts/Montserrat-SemiBold.ttf)
  set_target_properties(MannaAssets PROPERTIES POSITION_INDEPENDENT_CODE ON)
  set(MANNA_PLUGIN_SOURCES plugin/PluginProcessor.cpp plugin/PluginEditor.cpp)
  target_sources(Manna PRIVATE ${MANNA_PLUGIN_SOURCES})
  target_include_directories(Manna PRIVATE plugin)
  target_compile_definitions(Manna PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
  target_link_libraries(Manna PRIVATE manna_core MannaAssets juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)
  set_target_properties(manna_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

  juce_add_console_app(MannaCheck PRODUCT_NAME "MannaCheck")
  target_sources(MannaCheck PRIVATE tests/PluginCheck.cpp ${MANNA_PLUGIN_SOURCES})
  target_include_directories(MannaCheck PRIVATE plugin)
  target_compile_definitions(MannaCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1 JucePlugin_Name="MANNA")
  target_link_libraries(MannaCheck PRIVATE manna_core MannaAssets juce::juce_audio_utils juce::juce_recommended_config_flags)
endif()
