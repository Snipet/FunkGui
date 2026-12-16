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
#   funkgui_add_example(<name> [ASSETS <folder>] [SHADERS <main.sc>...])
#
# ASSETS: a folder (relative to examples/) copied to assets/<name>/ beside the executable at every build; the example
# finds it with examples::besideExecutable(argv[0], "assets/<name>") (common/ExampleApp.h).
# SHADERS: custom fragment shaders (gpu/ShaderLibrary.h), each the main() of one, relative to examples/. Each is put
# after FunkGui's prelude (shaders/fs_custom_prelude.sc) and compiled at build time by the build's shaderc for this
# platform's renderer (Metal, Direct3D 11 or Vulkan), into <stem without .main>.bin.h on the example's include path,
# which holds `static const uint8_t fs_<stem>[]` (plasma.main.sc -> fs_plasma.bin.h, fs_plasma).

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
# and bgfx.cmake's, and SDL's when FunkGui fetched it (as tools/GalleryDesktop does).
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

# The build's shaderc and the platform's renderer, for SHADERS (cmake/FunkGuiTargets.cmake compiles FunkGui's own
# shaders with the same tool and arguments).
if(FUNKGUI_SHADERC)
  set(_fg_example_shaderc "${FUNKGUI_SHADERC}")
  set(_fg_example_shaderc_dep "${FUNKGUI_SHADERC}")
else()
  set(_fg_example_shaderc "$<TARGET_FILE:shaderc>")
  set(_fg_example_shaderc_dep shaderc)
endif()
if(APPLE)
  set(_fg_example_shader_target --platform osx -p metal)
elseif(WIN32)
  set(_fg_example_shader_target --platform windows -p s_5_0)
else()
  set(_fg_example_shader_target --platform linux -p spirv)
endif()

function(funkgui_add_example name)
  cmake_parse_arguments(PARSE_ARGV 1 _ex "" "ASSETS" "SHADERS")
  if(_ex_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "funkgui_add_example(${name} [ASSETS <folder>] [SHADERS <main.sc>...]): unexpected "
                        "'${_ex_UNPARSED_ARGUMENTS}'")
  endif()
  set(_target funkgui_example_${name})
  set(_source ${CMAKE_CURRENT_SOURCE_DIR}/${name}/${name}.cpp)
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
    set(_dir ${CMAKE_CURRENT_BINARY_DIR}/shaders/${name})
    set(_sc ${_dir}/fs_${_stem}.sc)
    # The prelude a host puts in front of its main(), joined at configure time (rewritten only when it changes).
    file(READ ${PROJECT_SOURCE_DIR}/shaders/fs_custom_prelude.sc _prelude)
    file(READ ${CMAKE_CURRENT_SOURCE_DIR}/${_main} _body)
    file(WRITE ${_sc}.new "${_prelude}${_body}")
    configure_file(${_sc}.new ${_sc} COPYONLY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/shaders/fs_custom_prelude.sc
                 ${CMAKE_CURRENT_SOURCE_DIR}/${_main})
    add_custom_command(OUTPUT ${_dir}/fs_${_stem}.bin.h
        COMMAND ${_fg_example_shaderc} -f ${_sc} -o ${_dir}/fs_${_stem}.bin.h --type fragment
                ${_fg_example_shader_target} --varyingdef ${PROJECT_SOURCE_DIR}/shaders/varying_custom.def.sc
                -i ${_fg_bgfx_src}/bgfx/src --bin2c fs_${_stem}
        DEPENDS ${_fg_example_shaderc_dep} ${_sc} ${PROJECT_SOURCE_DIR}/shaders/varying_custom.def.sc
        COMMENT "FunkGui example shaderc: ${_main}"
        VERBATIM)
    target_sources(${_target} PRIVATE ${_dir}/fs_${_stem}.bin.h)
    target_include_directories(${_target} PRIVATE ${_dir})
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
