# Headless VST3 host for the link gates (not part of the plugin build).
#   cmake -S tests/host -B build-host -DJUCE_DIR=/path/to/JUCE-8.0.6 && cmake --build build-host
cmake_minimum_required(VERSION 3.22)
project(OmegaLinkHost VERSION 0.5.0)
add_subdirectory(${JUCE_DIR} JUCE)
juce_add_console_app(OmegaLinkHost PRODUCT_NAME "OmegaLinkHost")
target_sources(OmegaLinkHost PRIVATE OmegaLinkHost.cpp)
target_compile_features(OmegaLinkHost PRIVATE cxx_std_17)
target_compile_definitions(OmegaLinkHost PRIVATE JUCE_PLUGINHOST_VST3=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(OmegaLinkHost PRIVATE juce::juce_audio_processors juce::juce_audio_utils juce::juce_recommended_config_flags)
