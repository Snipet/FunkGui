# examples/juce_plugin: a JUCE audio plug-in whose editor is a funkgui::ui::View (juce_plugin.cpp). Added by
# examples/CMakeLists.txt in a JUCE build with FunkGui::gpu (the `agent-gui` preset). The target is set up exactly as
# the main README's "Using FunkGui from CMake" tells a plug-in to be: juce_add_plugin, FunkGui::core and FunkGui::gpu
# linked PRIVATE, then funkgui_configure_product, funkgui_compile_shaders and funkgui_add_font.
#
#   funkgui_example_juce_plugin              the plug-in's shared code (JUCE's naming: <target>_<format> below)
#   funkgui_example_juce_plugin_Standalone   <build>/examples/juce_plugin/funkgui_example_juce_plugin_artefacts/
#                                            <config>/Standalone/FunkGui Gain
#   funkgui_example_juce_plugin_VST3         .../VST3/FunkGui Gain.vst3 (copied nowhere: no COPY_PLUGIN_AFTER_BUILD)
#
# Unlike FunkGui's own tools and tests, the plug-in compiles JUCE's modules itself with the plug-in's configuration
# (JucePlugin_* defines), as a product does: it cannot share FunkGuiJuce, which is built as a JUCE application.

set(_fg_plugin funkgui_example_juce_plugin)
juce_add_plugin(${_fg_plugin}
    COMPANY_NAME             FunkGui
    BUNDLE_ID                org.funkgui.examples.gain
    PLUGIN_MANUFACTURER_CODE Fkgu
    PLUGIN_CODE              FgGn
    FORMATS                  Standalone VST3
    PRODUCT_NAME             "FunkGui Gain"
    VERSION                  ${PROJECT_VERSION}
    IS_SYNTH                 FALSE
    NEEDS_MIDI_INPUT         FALSE
    NEEDS_MIDI_OUTPUT        FALSE
    COPY_PLUGIN_AFTER_BUILD  FALSE)
target_sources(${_fg_plugin} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/juce_plugin.cpp)
target_compile_definitions(${_fg_plugin} PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(${_fg_plugin}
    PRIVATE FunkGui::core FunkGui::gpu juce::juce_audio_utils
    PUBLIC  juce::juce_recommended_config_flags)
funkgui_configure_product(${_fg_plugin} PRODUCT FunkGuiGain OBJC_PREFIX FunkGuiGain ENV_PREFIX FUNKGUI_GAIN_
                          PREFS_FOLDER FunkGuiExamples)
funkgui_compile_shaders(${_fg_plugin})              # the embedded shaders are built before the plug-in
funkgui_add_font(${_fg_plugin})                     # the font's and bgfx's licences beside each format

# FunkGui's warnings (-Werror) on this example's own source; JUCE's and FunkGui's sources compile as a product's do.
get_property(_fg_plugin_warn GLOBAL PROPERTY FUNKGUI_STRICT_WARNINGS)
get_property(_fg_plugin_fp GLOBAL PROPERTY FUNKGUI_FP_CONTRACT_OFF)
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/juce_plugin.cpp PROPERTIES
                            COMPILE_OPTIONS "${_fg_plugin_warn};${_fg_plugin_fp}")

# Every format is built by funkgui_examples (and so by `funkgui_tools`); none is part of `all`, nor is JUCE's VST3
# manifest helper, which juce_add_plugin adds here.
foreach(_fg_t ${_fg_plugin} ${_fg_plugin}_Standalone ${_fg_plugin}_VST3 juce_vst3_helper)
  if(TARGET ${_fg_t})
    set_target_properties(${_fg_t} PROPERTIES EXCLUDE_FROM_ALL TRUE)
  endif()
endforeach()
add_dependencies(funkgui_examples ${_fg_plugin}_All)
