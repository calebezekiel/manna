cmake_minimum_required(VERSION 3.22)

# OMEGA by 316. Mac: VST3 + AU.  Windows: VST3.
project(OMEGA VERSION 0.5.0)

if(APPLE)
    set(PLUGIN_FORMATS VST3 AU)
else()
    set(PLUGIN_FORMATS VST3)
endif()

# JUCE: -DJUCE_DIR=/path, else the copy in .tools/JUCE (this Mac), else download 8.0.6 (GitHub builds).
if(NOT DEFINED JUCE_DIR AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.tools/JUCE/CMakeLists.txt")
    set(JUCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.tools/JUCE")
endif()
if(DEFINED JUCE_DIR)
    add_subdirectory(${JUCE_DIR} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.6
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

# Plugin IDs: never change once users have sessions saved with OMEGA.
juce_add_plugin(OMEGA
    COMPANY_NAME "316"
    BUNDLE_ID com.omega.omega
    PLUGIN_MANUFACTURER_CODE Omga
    PLUGIN_CODE Omg1
    FORMATS ${PLUGIN_FORMATS}
    PRODUCT_NAME "OMEGA"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Mastering Dynamics
    AU_MAIN_TYPE kAudioUnitType_Effect)

# Caleb's OMEGA artwork (the interface is drawn on top of it)
juce_add_binary_data(OmegaArt SOURCES Assets/omega-clean.jpg Assets/omega-compact.jpg Assets/knob-cap.png Assets/fonts/UnifrakturMaguntia-Book.ttf Assets/316-crest.jpg Assets/316-numerals.png)
set_target_properties(OmegaArt PROPERTIES POSITION_INDEPENDENT_CODE ON)

set(OMEGA_SOURCES Source/PluginProcessor.cpp Source/PluginEditor.cpp)
set(OMEGA_DEFS JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)

target_sources(OMEGA PRIVATE ${OMEGA_SOURCES})
target_include_directories(OMEGA PRIVATE Source)   # link/ and covenant/ (ALPHA-OMEGA link)
target_compile_features(OMEGA PRIVATE cxx_std_17)
target_compile_definitions(OMEGA PUBLIC ${OMEGA_DEFS})
target_link_libraries(OMEGA
    PRIVATE OmegaArt juce::juce_audio_utils juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

# Headless check: cmake -B build -DOMEGA_CHECK=ON && cmake --build build --target OmegaCheck
option(OMEGA_CHECK "Build the OmegaCheck test tool" OFF)
if(OMEGA_CHECK)
    juce_add_console_app(OmegaCheck PRODUCT_NAME "OmegaCheck")
    target_sources(OmegaCheck PRIVATE tests/OmegaCheck.cpp ${OMEGA_SOURCES})
    target_compile_features(OmegaCheck PRIVATE cxx_std_17)
    target_compile_definitions(OmegaCheck PRIVATE ${OMEGA_DEFS} JUCE_MODAL_LOOPS_PERMITTED=1 OMEGA_CHECK_BUILD=1)
    target_link_libraries(OmegaCheck PRIVATE OmegaArt juce::juce_audio_utils juce::juce_dsp juce::juce_recommended_config_flags)
endif()
