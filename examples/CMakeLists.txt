# examples/: small, complete desktop applications, one a feature (examples/README.md). Added by the top-level
# CMakeLists.txt when FUNKGUI_BUILD_EXAMPLES is ON (the default at top level with FUNKGUI_WITH_DESKTOP: the `desktop`
# preset), so FunkGui::desktop is there.
#
#   funkgui_examples           every example; built by `funkgui_tools`, so the preset's usual build builds them
#   funkgui_example_<name>     examples/<name>/<name>.cpp over FunkGui::core, ::gpu and ::desktop: a plain executable
#                              in <build>/examples/, with the licences of what it holds in licences/ and its assets in
#                              assets/<name>/ beside it. EXCLUDE_FROM_ALL.
#   fg.examples.run.<name>     (with FUNKGUI_BUILD_TESTS) runs it with --hidden --frames 30 --shot: a hidden window on
#                              the platform's GPU path, every frame drawn, and the last one read back and written as a
#                              PNG to its sandbox; it fails when the window cannot open or the frame is blank.
#
# Adding an example: write examples/<name>/<name>.cpp (the existing ones show the shape: a Panel, then main() under
# #ifndef FUNKGUI_EXAMPLES_NO_MAIN) and add one line below. test/unit/examples.cpp includes the file to run its Panel
# headless (fg.examples).
#
#   funkgui_add_example(<name> [ASSETS <folder>] [SHADERS <main.sc>...] [SOURCES <file.cpp>...])
#
# ASSETS: a folder (relative to examples/) copied to assets/<name>/ beside the executable at every build; the example
# finds it with examples::besideExecutable("assets/<name>") (common/ExampleApp.h: funkgui::desktop::App::basePath()).
# SHADERS: custom fragment shaders (gpu/ShaderLibrary.h), each the main() of one, relative to examples/, compiled by
# funkgui_add_fragment_shader (cmake/FunkGuiTargets.cmake: the same call an application of your own makes) into
# fs_<stem>.bin.h on the example's include path, which holds `static const uint8_t fs_<stem>[]` (plasma.main.sc ->
# fs_plasma.bin.h, fs_plasma).
# SOURCES: an example in several files: its sources, relative to examples/ (default: <name>/<name>.cpp).

add_custom_target(funkgui_examples)
if(TARGET funkgui_tools)
  add_dependencies(funkgui_tools funkgui_examples)    # `--target all funkgui_tools funkgui_tests` builds them
endif()

# ---- JUCE: the plug-in example ----------------------------------------------------------------------------------------
# A JUCE build (`agent-gui`) has no FunkGui::desktop, so it builds juce_plugin/ (a plug-in whose editor is a ui::View,
# with FunkGui::gpu) and none of the desktop examples below. A build without JUCE never reads this block's targets.
if(FUNKGUI_WITH_JUCE)
  if(TARGET FunkGui::gpu)
    add_subdirectory(juce_plugin)
  endif()
  return()
endif()

# The licences of what every example holds, once, in licences/ beside them: the bundled face's, bgfx's, bx's, bimg's
# and bgfx.cmake's, stb's and nanosvg's (FUNKGUI_LICENCE_FILES: the decoders FunkGui::core compiles in), and SDL's when
# FunkGui fetched it (as tools/GalleryDesktop does). The fonts example ships Inter, whose OFL (fonts/Inter/LICENSE.txt)
# its ASSETS copy puts beside the font, in assets/fonts/.
get_property(_fg_example_licences GLOBAL PROPERTY FUNKGUI_LICENCE_FILES)
list(APPEND _fg_example_licences ${PROJECT_SOURCE_DIR}/fonts/JetBrainsMono-LICENSE.txt)
set(_fg_example_licence_copy
    COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/licences
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_fg_example_licences} ${CMAKE_CURRENT_BINARY_DIR}/licences)
if(FUNKGUI_SDL_SOURCE_DIR AND EXISTS "${FUNKGUI_SDL_SOURCE_DIR}/LICENSE.txt")
  list(APPEND _fg_example_licence_copy
       COMMAND ${CMAKE_COMMAND} -E copy_if_different ${FUNKGUI_SDL_SOURCE_DIR}/LICENSE.txt
               ${CMAKE_CURRENT_BINARY_DIR}/licences/SDL-LICENSE.txt)
endif()
add_custom_target(funkgui_examples_licences ${_fg_example_licence_copy} VERBATIM)

function(funkgui_add_example name)
  cmake_parse_arguments(PARSE_ARGV 1 _ex "" "ASSETS" "SHADERS;SOURCES")
  if(_ex_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "funkgui_add_example(${name} [ASSETS <folder>] [SHADERS <main.sc>...] [SOURCES <file>...]): "
                        "unexpected '${_ex_UNPARSED_ARGUMENTS}'")
  endif()
  set(_target funkgui_example_${name})
  set(_source ${CMAKE_CURRENT_SOURCE_DIR}/${name}/${name}.cpp)
  if(_ex_SOURCES)
    list(TRANSFORM _ex_SOURCES PREPEND ${CMAKE_CURRENT_SOURCE_DIR}/ OUTPUT_VARIABLE _source)
  endif()
  add_executable(${_target} EXCLUDE_FROM_ALL ${_source})
  set_target_properties(${_target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
  target_link_libraries(${_target} PRIVATE FunkGui::core FunkGui::gpu FunkGui::desktop)
  funkgui_configure_product(${_target} PRODUCT FunkGuiExamples OBJC_PREFIX FunkGuiExamples ENV_PREFIX FUNKGUI_
                            PREFS_FOLDER FunkGuiExamples)
  funkgui_compile_shaders(${_target})
  _funkgui_internal_target(${_target} ${_source})     # FunkGui's warnings (-Werror) and flags
  add_dependencies(${_target} funkgui_examples_licences)
  add_dependencies(funkgui_examples ${_target})

  if(_ex_ASSETS)
    add_custom_target(${_target}_assets
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CMAKE_CURRENT_SOURCE_DIR}/${_ex_ASSETS}
                $<TARGET_FILE_DIR:${_target}>/assets/${name}
        VERBATIM)
    add_dependencies(${_target} ${_target}_assets)
  endif()

  foreach(_main IN LISTS _ex_SHADERS)
    get_filename_component(_stem ${_main} NAME)
    string(REGEX REPLACE "\\.main\\.sc$|\\.sc$" "" _stem "${_stem}")
    funkgui_add_fragment_shader(${_target} NAME fs_${_stem} SOURCE ${_main})
  endforeach()

  # The GPU run: a hidden window, 30 frames on the pinned clock, the last one read back (non-blank) and kept.
  if(FUNKGUI_BUILD_TESTS AND TARGET funkgui_tests)
    set(_test fg.examples.run.${name})
    set(_sandbox ${CMAKE_BINARY_DIR}/sandbox/${_test})
    file(MAKE_DIRECTORY ${_sandbox})
    add_test(NAME ${_test} COMMAND ${_target} --hidden --frames 30 --shot ${_sandbox}/example-${name}.png
             WORKING_DIRECTORY ${_sandbox})
    set_tests_properties(${_test} PROPERTIES LABELS "verify;fg;gpu;examples" TIMEOUT 300
                         ENVIRONMENT "FUNKGUI_PREFS_DIR=${_sandbox}/prefs")
    set_property(GLOBAL APPEND PROPERTY FUNKGUI_TEST_NAMES ${_test})
    add_dependencies(funkgui_tests ${_target})
  endif()
endfunction()

# ---- The examples: one line each -------------------------------------------------------------------------------------
funkgui_add_example(hello_window)
funkgui_add_example(canvas)
funkgui_add_example(gradients)
funkgui_add_example(images ASSETS images/assets)
funkgui_add_example(windows)
funkgui_add_example(plugin_widgets)
funkgui_add_example(custom_shader SHADERS custom_shader/plasma.main.sc)
funkgui_add_example(styling)
funkgui_add_example(flexbox)
funkgui_add_example(stylesheet)
funkgui_add_example(fonts ASSETS ../fonts/Inter)    # Inter and its licence, from the repository's fonts/Inter/
add_custom_command(TARGET funkgui_example_fonts POST_BUILD    # and the bundled face's upstream file, its fallback
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PROJECT_SOURCE_DIR}/fonts/upstream/JetBrainsMono-Regular.ttf
            $<TARGET_FILE_DIR:funkgui_example_fonts>/assets/fonts/JetBrainsMono-Regular.ttf VERBATIM)
funkgui_add_example(app ASSETS ../fonts/Inter SOURCES app/main.cpp app/NotesView.cpp app/NotesCommands.cpp
                    app/NoteWindow.cpp)
funkgui_add_example(controls ASSETS ../fonts/Inter)    # Inter and its licence, in assets/controls/
funkgui_add_example(markdown ASSETS ../fonts/Inter)    # Inter and its licence, in assets/markdown/
funkgui_add_example(animation ASSETS images/assets)    # spinner.gif, and Inter beside it:
add_custom_command(TARGET funkgui_example_animation POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${PROJECT_SOURCE_DIR}/fonts/Inter/Inter-Regular-Latin.ttf
            $<TARGET_FILE_DIR:funkgui_example_animation>/assets/animation/Inter-Regular-Latin.ttf VERBATIM)

# ---- The package: every example, its assets, the licences and a README.txt, in one folder to download and run -------
include(${CMAKE_CURRENT_SOURCE_DIR}/Package.cmake)   # funkgui_examples_package (examples/Package.cmake)
