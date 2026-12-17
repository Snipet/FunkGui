# FunkGui targets and consumer functions (FCompressor docs/design/02-funkgui-and-ui.md §1.2, §1.5–§1.9; 03 §1.2).
# Included once from FunkGui's top-level CMakeLists.txt, after cmake/FunkGuiDeps.cmake.
#
# Frozen from FZ0 (add, never rename or remove): the targets FunkGui::{harness,core,gpu,presets} (FunkGuiHarness,
# FunkGuiCore, FunkGuiGpu, FunkPresets), FunkGui, FunkGuiFonts, FunkGuiShaders, the tool targets, FUNKGUI_VERSION,
# FUNKGUI_GENERATED_DIR, and the functions funkgui_configure_product, funkgui_compile_shaders, funkgui_add_font and
# funkgui_add_tool. Added in v0.12.0: FunkGuiShaderText (every configuration) and FunkGui::web (FunkGuiWeb, Emscripten).
# Added in v0.29.0: the function funkgui_add_fragment_shader (configurations with bgfx).
#
# Every source list is a per-directory glob with CONFIGURE_DEPENDS, so later cards add files, never CMake edits
# (03 §1.1, K3 #2):
#   src/{core,text,canvas,panel,params,widgets,a11y,live,prefs,media,ui,juce}/**   -> FunkGuiCore  (C++ only, no bgfx,
#                                                                              no ObjC)
#     FUNKGUI_WITH_JUCE=OFF (v0.12.0): src/nojuce/** in place of src/juce/**. Everything in core that includes JUCE
#     lives under src/juce/ (the atlas bake, the PNG encoder, the properties-file preferences, JuceParamPort,
#     MenuLook, …); src/nojuce/ holds what a JUCE-free build defines instead. The other nine directories are
#     JUCE-free, which the `nojuce` and `web` presets prove by compiling them with no JUCE on the include path.
#   src/gpu/**                                                           -> FunkGuiGpu   (.cpp and .mm; *.mm on
#                                                                           Apple only, src/gpu/linux/** on Linux
#                                                                           only, src/gpu/win/** on Windows only)
#     FUNKGUI_WITH_JUCE=OFF (v0.28.0): only the files that name no JUCE symbol (_fg_gpu_without_juce below) and
#     src/gpu/nojuce/** (what such a build defines in place of a JUCE-bound file); with JUCE, everything but
#     src/gpu/nojuce/**, which is every file FunkGuiGpu had before v0.28.0.
#   src/desktop/**                                                       -> FunkGuiDesktop (v0.28.0; only with
#                                                                           FUNKGUI_WITH_DESKTOP)
#   src/presets/**                                                       -> FunkPresets  (empty placeholder until then)
#   src/web/**                                                           -> FunkGuiWeb   (v0.12.0; Emscripten only)
#   tools/*.cpp                                                          -> tool FunkGui<Stem> (FrameRender.cpp ->
#                                                                           funkgui_framerender); tools/*/CMakeLists.txt
#                                                                           are added as subdirectories

set(FUNKGUI_GENERATED_DIR ${FunkGui_BINARY_DIR}/generated CACHE INTERNAL "FunkGui generated headers (shaders)")

# State the consumer-facing functions need. They run in the consumer's scope, which cannot see FunkGui's normal
# variables, so it lives in global properties.
set_property(GLOBAL PROPERTY FUNKGUI_SOURCE_DIR "${PROJECT_SOURCE_DIR}")
if(FUNKGUI_WITH_BGFX AND NOT FUNKGUI_HARNESS_ONLY)
  set_property(GLOBAL PROPERTY FUNKGUI_GPU ON)
else()
  set_property(GLOBAL PROPERTY FUNKGUI_GPU OFF)
endif()
if(FUNKGUI_WITH_JUCE AND NOT FUNKGUI_HARNESS_ONLY)              # v0.12.0: this configuration has JUCE under it
  set_property(GLOBAL PROPERTY FUNKGUI_JUCE ON)
else()
  set_property(GLOBAL PROPERTY FUNKGUI_JUCE OFF)
endif()

# Warnings for FunkGui's own sources in FunkGui's own targets (tools, tests): the FunkGui test rule of 02 §3.11 and
# CLAUDE.md. Applied per source file, so JUCE's and bgfx's sources compiled into the same targets never get them.
#
# clang-cl (v0.28.0: FunkGui's own build on Windows): it reads -Wall as cl's /Wall, which is Clang's -Weverything, so
# -Wall -Wextra is spelt /W4 there and -Werror /WX; the other -W flags it takes as Clang does. Flags cl does not have
# go through /clang: (FUNKGUI_FP_CONTRACT_OFF, the -ffp-contract=off of FunkGui's own targets).
if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
  set(FUNKGUI_STRICT_WARNINGS /W4 -Wshadow -Wpedantic -Wno-language-extension-token
                              -Wno-nonportable-system-include-path -Wno-microsoft-enum-value -Wno-unknown-pragmas)
  if(FUNKGUI_WERROR)
    list(APPEND FUNKGUI_STRICT_WARNINGS /WX)
  endif()
  set(_fg_fp_contract_off /clang:-ffp-contract=off)
else()
  set(FUNKGUI_STRICT_WARNINGS -Wall -Wextra -Wshadow -Wpedantic)
  if(FUNKGUI_WERROR)
    list(APPEND FUNKGUI_STRICT_WARNINGS -Werror)
  endif()
  set(_fg_fp_contract_off -ffp-contract=off)
endif()
set_property(GLOBAL PROPERTY FUNKGUI_STRICT_WARNINGS "${FUNKGUI_STRICT_WARNINGS}")
set_property(GLOBAL PROPERTY FUNKGUI_FP_CONTRACT_OFF "${_fg_fp_contract_off}")

#=======================================================================================================================
# FunkGuiHarness (FunkGui::harness): header-only, JUCE-free Harness v2 (03 §3.2). Available in every configuration.
#=======================================================================================================================
add_library(FunkGuiHarness INTERFACE)
add_library(FunkGui::harness ALIAS FunkGuiHarness)
target_include_directories(FunkGuiHarness INTERFACE ${PROJECT_SOURCE_DIR}/include)
target_compile_features(FunkGuiHarness INTERFACE cxx_std_20)
# The harness exports the same include root as FunkGui::core, so it carries the same answer to FUNKGUI_HAS_JUCE
# (include/funkgui/core/HasJuce.h): a target that links only the harness must not read a JUCE-free build as a JUCE one.
# Not in a harness-only configuration, which has no core.
if(NOT FUNKGUI_HARNESS_ONLY)
  if(FUNKGUI_WITH_JUCE)
    target_compile_definitions(FunkGuiHarness INTERFACE FUNKGUI_HAS_JUCE=1)
  else()
    target_compile_definitions(FunkGuiHarness INTERFACE FUNKGUI_HAS_JUCE=0)
  endif()
endif()

#=======================================================================================================================
# Consumer functions (02 §1.5, §1.6, §1.8; 03 §1.2). Defined in every configuration.
#=======================================================================================================================

# funkgui_configure_product(<target> PRODUCT <name> OBJC_PREFIX <identifier> ENV_PREFIX <prefix> PREFS_FOLDER <folder>)
#
# Product identity as PRIVATE definitions on <target> (02 §1.8), read by include/funkgui/core/Config.h, which fails to
# compile when any is missing. Also gives FunkGui's sources compiled in <target> their own module's public header
# directory for the snapshot's same-stem includes (src/<m>/X.cpp: #include "X.h" -> include/funkgui/<m>/X.h), set per
# source file so that no flat include directory reaches the consumer's own code.
function(funkgui_configure_product target)
  cmake_parse_arguments(PARSE_ARGV 1 _fg "" "PRODUCT;OBJC_PREFIX;ENV_PREFIX;PREFS_FOLDER" "")
  if(NOT TARGET ${target})
    message(FATAL_ERROR "funkgui_configure_product: '${target}' is not a target")
  endif()
  if(_fg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "funkgui_configure_product(${target}): unexpected arguments '${_fg_UNPARSED_ARGUMENTS}'")
  endif()
  foreach(_k PRODUCT OBJC_PREFIX ENV_PREFIX PREFS_FOLDER)
    if("${_fg_${_k}}" STREQUAL "")
      message(FATAL_ERROR "funkgui_configure_product(${target}): ${_k} is required "
                          "(PRODUCT <name> OBJC_PREFIX <identifier> ENV_PREFIX <prefix> PREFS_FOLDER <folder>)")
    endif()
  endforeach()
  if(NOT _fg_PRODUCT MATCHES "^[^\"\\\\]+$")
    message(FATAL_ERROR "funkgui_configure_product(${target}): PRODUCT '${_fg_PRODUCT}' may not contain quotes or "
                        "backslashes")
  endif()
  if(NOT _fg_OBJC_PREFIX MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
    message(FATAL_ERROR "funkgui_configure_product(${target}): OBJC_PREFIX '${_fg_OBJC_PREFIX}' is not an identifier")
  endif()
  if(NOT _fg_ENV_PREFIX MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
    message(FATAL_ERROR "funkgui_configure_product(${target}): ENV_PREFIX '${_fg_ENV_PREFIX}' must be letters, "
                        "digits and underscores (e.g. FCMP_)")
  endif()
  if(NOT _fg_PREFS_FOLDER MATCHES "^[^\"\\\\/]+$" OR _fg_PREFS_FOLDER MATCHES "^\\.\\.?$")
    message(FATAL_ERROR "funkgui_configure_product(${target}): PREFS_FOLDER '${_fg_PREFS_FOLDER}' must be one folder "
                        "name")
  endif()

  target_compile_definitions(${target} PRIVATE
      FUNKGUI_PRODUCT_NAME="${_fg_PRODUCT}"
      FUNKGUI_OBJC_PREFIX=${_fg_OBJC_PREFIX}
      FUNKGUI_ENV_PREFIX="${_fg_ENV_PREFIX}"
      FUNKGUI_PREFS_FOLDER="${_fg_PREFS_FOLDER}")
  set_target_properties(${target} PROPERTIES
      FUNKGUI_PRODUCT "${_fg_PRODUCT}" FUNKGUI_OBJC_PREFIX "${_fg_OBJC_PREFIX}"
      FUNKGUI_ENV_PREFIX "${_fg_ENV_PREFIX}" FUNKGUI_PREFS_FOLDER "${_fg_PREFS_FOLDER}")

  get_property(_modules GLOBAL PROPERTY FUNKGUI_SOURCE_MODULES)
  get_property(_root GLOBAL PROPERTY FUNKGUI_SOURCE_DIR)
  foreach(_m IN LISTS _modules)
    get_property(_srcs GLOBAL PROPERTY FUNKGUI_SOURCES_${_m})
    if(_srcs AND IS_DIRECTORY "${_root}/include/funkgui/${_m}")
      set_source_files_properties(${_srcs} TARGET_DIRECTORY ${target}
                                  PROPERTIES INCLUDE_DIRECTORIES "${_root}/include/funkgui/${_m}")
    endif()
  endforeach()
endfunction()

# funkgui_compile_shaders(<target>): build FunkGuiShaders (the embedded shader headers) before <target> (02 §1.5). An
# INTERFACE library cannot carry a build-order dependency, so every GPU consumer calls it. In a configuration without
# bgfx there are no shaders and the call does nothing.
function(funkgui_compile_shaders target)
  if(NOT TARGET ${target})
    message(FATAL_ERROR "funkgui_compile_shaders: '${target}' is not a target")
  endif()
  get_property(_gpu GLOBAL PROPERTY FUNKGUI_GPU)
  if(NOT _gpu)
    message(STATUS "FunkGui: funkgui_compile_shaders(${target}): FUNKGUI_WITH_BGFX is OFF, no shaders")
    return()
  endif()
  add_dependencies(${target} FunkGuiShaders)
endfunction()

# funkgui_add_fragment_shader(<target> NAME <symbol> SOURCE <main.sc>) (v0.29.0): a custom fragment shader of the
# consumer's (gpu/ShaderLibrary.h) compiled at build time and embedded in <target>. SOURCE (relative to the calling
# directory) is the shader's body: its main() and any helpers, which this puts after FunkGui's prelude
# (shaders/fs_custom_prelude.sc: `$input v_uv, v_px`, <bgfx_shader.sh>, u_viewSize, u_rect, u_params), joined at
# configure time (the joined file is rewritten only when it changes, and either file changing configures again). The
# build's own shaderc (the stamped prebuilt FUNKGUI_SHADERC, or the `shaderc` target) compiles it with
# shaders/varying_custom.def.sc and bgfx's src/ for this platform's renderer: Metal on Apple, Direct3D 11 (s_5_0) on
# Windows, Vulkan (SPIR-V) elsewhere, the one BgfxContext runs. The output is <symbol>.bin.h, on <target>'s include
# path (PRIVATE), holding `static const uint8_t <symbol>[]`: hand it to funkgui::shaders::set(id, <symbol>,
# sizeof <symbol>, why) once bgfx runs. shaderc's errors fail the build. Call it once a shader; several shaders in one
# target need several NAMEs. A configuration without bgfx has no shaderc: the call is a FATAL_ERROR there.
#
#   funkgui_add_fragment_shader(MyApp NAME fs_plasma SOURCE shaders/plasma.main.sc)   # #include "fs_plasma.bin.h"
if(FUNKGUI_WITH_BGFX AND NOT FUNKGUI_HARNESS_ONLY)
  # What the function needs in the consumer's scope (cmake/FunkGuiDeps.cmake has chosen shaderc and bgfx by now).
  if(FUNKGUI_SHADERC)
    set_property(GLOBAL PROPERTY FUNKGUI_SHADERC_COMMAND "${FUNKGUI_SHADERC}")
    set_property(GLOBAL PROPERTY FUNKGUI_SHADERC_DEPENDS "${FUNKGUI_SHADERC}")
  else()
    set_property(GLOBAL PROPERTY FUNKGUI_SHADERC_COMMAND "$<TARGET_FILE:shaderc>")
    set_property(GLOBAL PROPERTY FUNKGUI_SHADERC_DEPENDS shaderc)
  endif()
  set_property(GLOBAL PROPERTY FUNKGUI_BGFX_SHADER_INCLUDE "${_fg_bgfx_src}/bgfx/src")
endif()
function(funkgui_add_fragment_shader target)
  cmake_parse_arguments(PARSE_ARGV 1 _fs "" "NAME;SOURCE" "")
  set(_usage "funkgui_add_fragment_shader(<target> NAME <symbol> SOURCE <main.sc>)")
  if(NOT TARGET ${target})
    message(FATAL_ERROR "${_usage}: '${target}' is not a target")
  endif()
  if(_fs_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "${_usage}: unexpected '${_fs_UNPARSED_ARGUMENTS}'")
  endif()
  if(NOT _fs_NAME MATCHES "^[A-Za-z_][A-Za-z0-9_]*$")
    message(FATAL_ERROR "${_usage}: NAME '${_fs_NAME}' is not a C identifier")
  endif()
  if("${_fs_SOURCE}" STREQUAL "")
    message(FATAL_ERROR "${_usage}: SOURCE is required")
  endif()
  get_property(_gpu GLOBAL PROPERTY FUNKGUI_GPU)
  if(NOT _gpu)
    message(FATAL_ERROR "${_usage}: FUNKGUI_WITH_BGFX is OFF, so there is no shaderc to compile ${_fs_SOURCE} with")
  endif()
  get_filename_component(_body "${_fs_SOURCE}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
  if(NOT EXISTS "${_body}")
    message(FATAL_ERROR "${_usage}: SOURCE ${_body} does not exist")
  endif()
  get_property(_root GLOBAL PROPERTY FUNKGUI_SOURCE_DIR)
  get_property(_shaderc GLOBAL PROPERTY FUNKGUI_SHADERC_COMMAND)
  get_property(_shaderc_dep GLOBAL PROPERTY FUNKGUI_SHADERC_DEPENDS)
  get_property(_bgfx_include GLOBAL PROPERTY FUNKGUI_BGFX_SHADER_INCLUDE)
  if(APPLE)
    set(_platform --platform osx -p metal)
  elseif(WIN32)
    set(_platform --platform windows -p s_5_0)
  else()
    set(_platform --platform linux -p spirv)
  endif()

  set(_dir ${CMAKE_CURRENT_BINARY_DIR}/funkgui-shaders/${target})
  set(_sc ${_dir}/${_fs_NAME}.sc)
  set(_out ${_dir}/${_fs_NAME}.bin.h)
  set(_prelude ${_root}/shaders/fs_custom_prelude.sc)
  set(_varyings ${_root}/shaders/varying_custom.def.sc)
  file(READ "${_prelude}" _prelude_text)
  file(READ "${_body}" _body_text)
  file(WRITE "${_sc}.new" "${_prelude_text}${_body_text}")
  configure_file("${_sc}.new" "${_sc}" COPYONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_prelude}" "${_body}")
  add_custom_command(OUTPUT ${_out}
      COMMAND ${_shaderc} -f ${_sc} -o ${_out} --type fragment ${_platform} --varyingdef ${_varyings}
              -i ${_bgfx_include} --bin2c ${_fs_NAME}
      DEPENDS ${_shaderc_dep} ${_sc} ${_varyings}
      COMMENT "FunkGui shaderc: ${_fs_SOURCE} -> ${_fs_NAME}.bin.h"
      VERBATIM)
  target_sources(${target} PRIVATE ${_out})
  target_include_directories(${target} PRIVATE ${_dir})
endfunction()

# funkgui_add_font(<target>): the OFL licence of the bundled face (-> Resources/) and FUNKGUI_LICENCE_FILES
# (-> Resources/licences/): with bgfx, the bgfx, bx, bimg and bgfx.cmake licences taken from ${bgfx_SOURCE_DIR} at
# configure time; in every configuration with FunkGui::core (v0.29.0), stb-LICENSE.txt (stb_image, stb_truetype) and
# nanosvg-LICENSE.txt from third_party/, which core compiles in. They are MACOSX_PACKAGE_LOCATION sources of each of
# <target>_AU, <target>_VST3 and <target>_Standalone that exists, or of <target> itself when it is an app bundle
# (02 §1.6). Resources, never a POST_BUILD copy: a copy after JUCE's ad-hoc codesign broke the seal (HR
# CMakeLists.txt:379-400). v0.29.0: a configuration without bgfx bundles them too (FunkGui::core holds the bundled face
# and the vendored decoders there as well; before, the call did nothing without bgfx); only a FUNKGUI_HARNESS_ONLY one,
# which has no core and so nothing to credit, does nothing.
#
# Linux (v0.11.0) has no bundle resources to declare and no seal to break, so the files are copied at PRE_LINK: into
# the VST3 bundle's Contents/Resources (the macOS layout, beside JUCE's moduleinfo.json), and into licences/ beside any
# other target's executable (the Standalone, an app). PRE_LINK, not POST_BUILD: JUCE's COPY_PLUGIN_AFTER_BUILD step is a
# POST_BUILD command registered by juce_add_plugin, before this call, and would install the bundle without them.
#
# It copies no font by itself: the bundled face is compiled in, and a face loaded at run time (text/Fonts.h) is the
# application's to ship. v0.29.0 (additive; a call without these arguments does exactly what it did):
#   funkgui_add_font(<target> [INTER] [FONTS <file>...])
# INTER also ships FunkGui's Latin subset of Inter (fonts/Inter/Inter-Regular-Latin.ttf) as fonts/ beside the licences
# (Resources/fonts/ in a macOS bundle, so App::basePath() + "fonts/Inter-Regular-Latin.ttf" names it everywhere), and
# its OFL as licences/Inter-LICENSE.txt. FONTS copies the application's own files (faces and their licences; a
# relative path is from the calling CMakeLists.txt's directory) into the same fonts/ folder.
function(funkgui_add_font target)
  if(NOT TARGET ${target})
    message(FATAL_ERROR "funkgui_add_font: '${target}' is not a target")
  endif()
  cmake_parse_arguments(_af "INTER" "" "FONTS" ${ARGN})
  if(_af_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "funkgui_add_font(${target}): unknown arguments ${_af_UNPARSED_ARGUMENTS} "
                        "(usage: funkgui_add_font(<target> [INTER] [FONTS <file>...]))")
  endif()
  get_property(_licences GLOBAL PROPERTY FUNKGUI_LICENCE_FILES)
  if(NOT _licences)
    message(STATUS "FunkGui: funkgui_add_font(${target}): no FunkGui::core in this configuration, no licences to bundle")
    return()
  endif()
  get_property(_root GLOBAL PROPERTY FUNKGUI_SOURCE_DIR)
  set(_font_licence "${_root}/fonts/JetBrainsMono-LICENSE.txt")

  # v0.29.0: the faces to ship (INTER, FONTS), and Inter's licence under a name of its own among the licences.
  set(_faces "")
  if(_af_INTER)
    list(APPEND _faces "${_root}/fonts/Inter/Inter-Regular-Latin.ttf")
    set(_inter_licence "${CMAKE_CURRENT_BINARY_DIR}/funkgui-fonts/${target}/Inter-LICENSE.txt")
    configure_file("${_root}/fonts/Inter/LICENSE.txt" "${_inter_licence}" COPYONLY)
    list(APPEND _licences "${_inter_licence}")
  endif()
  foreach(_f IN LISTS _af_FONTS)
    get_filename_component(_f "${_f}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT EXISTS "${_f}")
      message(FATAL_ERROR "funkgui_add_font(${target}): FONTS file ${_f} does not exist")
    endif()
    list(APPEND _faces "${_f}")
  endforeach()

  set(_bundles "")
  foreach(_fmt AU VST3 Standalone)
    if(TARGET ${target}_${_fmt})
      list(APPEND _bundles ${target}_${_fmt})
    endif()
  endforeach()
  if(NOT _bundles)
    get_target_property(_is_bundle ${target} MACOSX_BUNDLE)
    get_target_property(_type ${target} TYPE)
    if(_is_bundle OR (NOT APPLE AND _type STREQUAL "EXECUTABLE"))
      set(_bundles ${target})
    else()
      message(FATAL_ERROR "funkgui_add_font(${target}): neither ${target}_{AU,VST3,Standalone} nor ${target} is a "
                          "bundle")
    endif()
  endif()
  foreach(_b IN LISTS _bundles)
    if(APPLE)
      target_sources(${_b} PRIVATE "${_font_licence}" ${_licences})
      set_source_files_properties("${_font_licence}" TARGET_DIRECTORY ${_b}
                                  PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
      set_source_files_properties(${_licences} TARGET_DIRECTORY ${_b}
                                  PROPERTIES MACOSX_PACKAGE_LOCATION Resources/licences)
      if(_faces)
        target_sources(${_b} PRIVATE ${_faces})
        set_source_files_properties(${_faces} TARGET_DIRECTORY ${_b}
                                    PROPERTIES MACOSX_PACKAGE_LOCATION Resources/fonts)
      endif()
    else()
      if(_b MATCHES "_VST3$")                        # <name>.vst3/Contents/<arch>-linux/<name>.so
        set(_font_dir "$<TARGET_FILE_DIR:${_b}>/../Resources")
        set(_lic_dir "$<TARGET_FILE_DIR:${_b}>/../Resources/licences")
      else()
        set(_font_dir "$<TARGET_FILE_DIR:${_b}>/licences")
        set(_lic_dir "$<TARGET_FILE_DIR:${_b}>/licences")
      endif()
      add_custom_command(TARGET ${_b} PRE_LINK
          COMMAND ${CMAKE_COMMAND} -E make_directory "${_font_dir}" "${_lic_dir}"
          COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_font_licence}" "${_font_dir}"
          COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_licences} "${_lic_dir}"
          VERBATIM)
      if(_faces)
        if(_b MATCHES "_VST3$")
          set(_faces_dir "$<TARGET_FILE_DIR:${_b}>/../Resources/fonts")
        else()
          set(_faces_dir "$<TARGET_FILE_DIR:${_b}>/fonts")
        endif()
        add_custom_command(TARGET ${_b} PRE_LINK
            COMMAND ${CMAKE_COMMAND} -E make_directory "${_faces_dir}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_faces} "${_faces_dir}"
            VERBATIM)
      endif()
    endif()
  endforeach()
endfunction()

# Internal: FunkGui's own tools and tests. They link the JUCE modules precompiled once into FunkGuiJuce (below)
# instead of compiling every module again per executable; they build with -ffp-contract=off (arch-neutral goldens,
# K2 #26g) and FunkGui's own sources, including SOURCES given here, get FUNKGUI_STRICT_WARNINGS.
function(_funkgui_internal_target target)
  set_target_properties(${target} PROPERTIES FUNKGUI_PRECOMPILED_JUCE ON)
  get_property(_fp GLOBAL PROPERTY FUNKGUI_FP_CONTRACT_OFF)
  target_compile_options(${target} PRIVATE ${_fp})
  # Windows (v0.28.0, FunkGui's own build there): UTF-8 sources, large objects, and windows.h without its min and max
  # macros and its rarely used parts, as the consumers that built FunkGui on Windows before define them (the forms
  # JUCE's own headers use, so they are no redefinitions there).
  if(WIN32)
    target_compile_options(${target} PRIVATE /utf-8 /bigobj)
    target_compile_definitions(${target} PRIVATE NOMINMAX= WIN32_LEAN_AND_MEAN=1 _CRT_SECURE_NO_WARNINGS)
  endif()
  target_compile_features(${target} PRIVATE cxx_std_20)
  get_property(_warn GLOBAL PROPERTY FUNKGUI_STRICT_WARNINGS)
  get_property(_lib GLOBAL PROPERTY FUNKGUI_ALL_SOURCES)
  if(ARGN OR _lib)
    set_source_files_properties(${ARGN} ${_lib} TARGET_DIRECTORY ${target} PROPERTIES COMPILE_OPTIONS "${_warn}")
  endif()
  # Emscripten (v0.12.0, the `web` preset): FunkGui's own executables are run by node (CTest's emulator), so they see
  # the host's file system and environment (goldens, candidates and sandboxes are host paths), return main()'s exit
  # code, and may grow their heap. Not one a browser loads (the target property FUNKGUI_BROWSER, set before this call:
  # test/web's page), which has no file system and whose runtime outlives main().
  if(EMSCRIPTEN)
    get_target_property(_type ${target} TYPE)
    get_target_property(_browser ${target} FUNKGUI_BROWSER)
    if(_type STREQUAL "EXECUTABLE" AND NOT _browser)
      target_link_options(${target} PRIVATE -sNODERAWFS=1 -sEXIT_RUNTIME=1 -sALLOW_MEMORY_GROWTH=1)
    endif()
  endif()
endfunction()

# Internal (v0.12.0): whether any of the given sources needs JUCE, told by its own unconditional includes: a line that
# starts with #include and names a JUCE module header, a header of include/funkgui/{juce,presets,gpu}/ or
# params/JuceParamPort.h. With FUNKGUI_WITH_JUCE=OFF such a tool or test is not defined; everything else is JUCE-free
# and is built there, so a file never has to be listed anywhere to take part (and one that is misjudged fails to
# compile in the `nojuce` preset).
function(_funkgui_needs_juce out_var)
  set(${out_var} OFF PARENT_SCOPE)
  foreach(_f IN LISTS ARGN)
    file(STRINGS "${_f}" _hit LIMIT_COUNT 1
         REGEX "^#include <(juce_[a-z_]+/|funkgui/(juce|presets|gpu)/|funkgui/params/JuceParamPort\\.h)")
    if(_hit)
      set(${out_var} ON PARENT_SCOPE)
      return()
    endif()
  endforeach()
endfunction()

# funkgui_add_tool(<name> SOURCES <files>... [GPU])
#
# A FunkGui tool (02 §1.2): a JUCE console app, EXCLUDE_FROM_ALL, linking FunkGui::core (+ ::gpu with GPU) and
# FunkGui::harness, with FunkGui's own product identity (environment prefix FUNKGUI_). Used for tools/*.cpp and by
# tools/<Name>/CMakeLists.txt. Built only when FUNKGUI_BUILD_TOOLS is ON; `funkgui_tools` builds them all.
# FUNKGUI_WITH_JUCE=OFF (v0.12.0): a plain executable; a tool whose sources need JUCE is not defined (its name is
# appended to the global property FUNKGUI_JUCE_ONLY_TOOLS, which test/CMakeLists.txt reads to skip its tests).
function(funkgui_add_tool name)
  cmake_parse_arguments(PARSE_ARGV 1 _fg "GPU" "" "SOURCES")
  if(NOT _fg_SOURCES OR _fg_UNPARSED_ARGUMENTS)
    message(FATAL_ERROR "funkgui_add_tool(${name} SOURCES <files>... [GPU])")
  endif()
  get_property(_gpu GLOBAL PROPERTY FUNKGUI_GPU)
  if(_fg_GPU AND NOT _gpu)
    message(STATUS "FunkGui: tool ${name} needs FUNKGUI_WITH_BGFX; not defined")
    return()
  endif()
  get_property(_juce GLOBAL PROPERTY FUNKGUI_JUCE)
  if(_juce)
    juce_add_console_app(${name} PRODUCT_NAME ${name})
  else()
    _funkgui_needs_juce(_needs ${_fg_SOURCES})
    if(_needs)
      message(STATUS "FunkGui: tool ${name} needs JUCE (FUNKGUI_WITH_JUCE is OFF); not defined")
      set_property(GLOBAL APPEND PROPERTY FUNKGUI_JUCE_ONLY_TOOLS ${name})
      return()
    endif()
    add_executable(${name})
  endif()
  set_target_properties(${name} PROPERTIES EXCLUDE_FROM_ALL TRUE)
  target_sources(${name} PRIVATE ${_fg_SOURCES})
  target_link_libraries(${name} PRIVATE FunkGui::core FunkGui::harness)
  funkgui_configure_product(${name} PRODUCT FunkGui OBJC_PREFIX FunkGuiTool ENV_PREFIX FUNKGUI_
                            PREFS_FOLDER FunkGui)
  if(_fg_GPU)
    target_link_libraries(${name} PRIVATE FunkGui::gpu)
    funkgui_compile_shaders(${name})
  endif()
  _funkgui_internal_target(${name} ${_fg_SOURCES})
  set_property(GLOBAL APPEND PROPERTY FUNKGUI_TOOL_TARGETS ${name})
endfunction()

#=======================================================================================================================
# FunkGuiShaderText (v0.12.0): the UI program as GLSL ES 3.00 text, <funkgui/shaders/ui.es300.h> in
# ${FUNKGUI_GENERATED_DIR}, for the WebGL2 sink (FunkGui::web, below). cmake/FunkGuiShaderText.cmake writes it from
# shaders/{vs_ui,fs_ui,varying.def}.sc (v0.20.0: and the image program, shaders/{vs_custom,fs_image,
# varying_custom.def}.sc) with CMake alone (no shaderc, no bgfx, no JUCE), so the target exists in every
# configuration and on every host, and fg.shader.web pins the same bytes in all of them. Nothing depends on it but
# FunkGui::web and that test: no other build runs it.
#=======================================================================================================================
set(_fg_text_header ${FUNKGUI_GENERATED_DIR}/funkgui/shaders/ui.es300.h)
set(_fg_text_inputs ${PROJECT_SOURCE_DIR}/shaders/vs_ui.sc ${PROJECT_SOURCE_DIR}/shaders/fs_ui.sc
                    ${PROJECT_SOURCE_DIR}/shaders/varying.def.sc
                    ${PROJECT_SOURCE_DIR}/shaders/vs_custom.sc ${PROJECT_SOURCE_DIR}/shaders/fs_image.sc
                    ${PROJECT_SOURCE_DIR}/shaders/varying_custom.def.sc    # v0.20.0: the image program too
                    ${PROJECT_SOURCE_DIR}/shaders/fs_gradient.sc           # v0.29.0: and the gradient program
                    ${PROJECT_SOURCE_DIR}/shaders/vs_gradient_batch.sc     # v0.29.0: and its batched twin
                    ${PROJECT_SOURCE_DIR}/shaders/fs_gradient_batch.sc
                    ${PROJECT_SOURCE_DIR}/shaders/varying_gradient_batch.def.sc)
file(MAKE_DIRECTORY ${FUNKGUI_GENERATED_DIR}/funkgui/shaders)
add_custom_command(OUTPUT ${_fg_text_header}
  COMMAND ${CMAKE_COMMAND} -DFUNKGUI_SHADER_DIR=${PROJECT_SOURCE_DIR}/shaders -DFUNKGUI_SHADER_OUT=${_fg_text_header}
          -P ${PROJECT_SOURCE_DIR}/cmake/FunkGuiShaderText.cmake
  DEPENDS ${_fg_text_inputs} ${PROJECT_SOURCE_DIR}/cmake/FunkGuiShaderText.cmake
  COMMENT "FunkGui: shaders/*.sc -> GLSL ES 3.00 text"
  VERBATIM)
add_custom_target(FunkGuiShaderText DEPENDS ${_fg_text_header})

if(FUNKGUI_HARNESS_ONLY)
  return()                                   # DSP-only consumers: FunkGui::harness and the functions, nothing else
endif()

#=======================================================================================================================
# Source globs, per directory (02 §1.1: anything that includes bgfx or Objective-C lives under gpu/)
#=======================================================================================================================
# v0.29.0: media (decoders: PNG, JPEG, GIF, SVG, over the vendored third_party/) and ui (styles, flexbox layout,
# elements, style sheets, components): plain C++, in every configuration.
set(_fg_core_modules core text canvas panel params widgets a11y live prefs media ui)
if(FUNKGUI_WITH_JUCE)
  list(APPEND _fg_core_modules juce)                 # what includes JUCE outside gpu/ and presets/
else()
  list(APPEND _fg_core_modules nojuce)               # v0.12.0: the JUCE-free counterparts of src/juce/
endif()
set(_fg_other_modules gpu presets)
if(EMSCRIPTEN)
  list(APPEND _fg_other_modules web)                 # v0.12.0: the WebGL2 sink; no other build globs src/web/
endif()
if(FUNKGUI_WITH_DESKTOP)
  list(APPEND _fg_other_modules desktop)             # v0.28.0: the SDL3 host; no other build globs src/desktop/
endif()
# v0.28.0: FunkGui::gpu without JUCE is these files of src/gpu/ (and src/gpu/nojuce/**): the bgfx context, the sink,
# the custom shaders, the image program, gpuInfo() and, on Apple's platforms, the Metal shader check. Every other
# file there includes JUCE (EditorHost, FramePump, HostServicesJuce, A11yBridge, GpuPicture, the render views, the
# cursors, the display link) and joins only with JUCE.
set(_fg_gpu_without_juce "/src/gpu/(BgfxContext|BgfxSink|ShaderLibrary|ImageGpu|GradientGpu|TextGpu|GpuInfo)\\.cpp$|/src/gpu/nojuce/")
set(_fg_gpu_mm_without_juce "/src/gpu/ShaderCheckMetal\\.mm$")
set(_fg_core_sources "")
set(_fg_all_sources "")
foreach(_m IN LISTS _fg_core_modules _fg_other_modules)
  file(GLOB_RECURSE _cpp CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/src/${_m}/*.cpp)
  file(GLOB_RECURSE _mm CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/src/${_m}/*.mm)
  if(_mm AND NOT _m STREQUAL "gpu")
    message(FATAL_ERROR "FunkGui: Objective-C++ belongs under src/gpu/ (02 §1.1): ${_mm}")
  endif()
  # Platform sources (v0.11.0): *.mm is Apple's, src/<module>/linux/** is Linux's, src/<module>/win/** Windows'
  # (v0.24.0); each compiles only there.
  if(NOT APPLE)
    set(_mm "")
  endif()
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(FILTER _cpp EXCLUDE REGEX "/src/${_m}/linux/")
  endif()
  if(NOT WIN32)
    list(FILTER _cpp EXCLUDE REGEX "/src/${_m}/win/")
  endif()
  # v0.29.0 (MAC-RESIZE): src/gpu/MetalLayerSetup.mm is FunkGui::desktop's one Objective-C file (the window's
  # CAMetalLayer; src/gpu/MetalLayerSetup.h). It lives under src/gpu/ (where Objective-C may) but compiles only into
  # the desktop target on Apple's platforms, never into FunkGui::gpu (a JUCE build compiles what it did before).
  if(_m STREQUAL "gpu")
    list(FILTER _mm EXCLUDE REGEX "/src/gpu/MetalLayerSetup\\.mm$")
  elseif(_m STREQUAL "desktop" AND APPLE)
    list(APPEND _mm ${PROJECT_SOURCE_DIR}/src/gpu/MetalLayerSetup.mm)
  endif()
  if(_m STREQUAL "gpu")
    if(FUNKGUI_WITH_JUCE)
      list(FILTER _cpp EXCLUDE REGEX "/src/gpu/nojuce/")
    else()
      list(FILTER _cpp INCLUDE REGEX "${_fg_gpu_without_juce}")
      list(FILTER _mm INCLUDE REGEX "${_fg_gpu_mm_without_juce}")
    endif()
  endif()
  set(_fg_sources_${_m} ${_cpp} ${_mm})
  set_property(GLOBAL PROPERTY FUNKGUI_SOURCES_${_m} "${_fg_sources_${_m}}")
  set_property(GLOBAL APPEND PROPERTY FUNKGUI_SOURCE_MODULES ${_m})
  list(APPEND _fg_all_sources ${_fg_sources_${_m}})
  if(_m IN_LIST _fg_core_modules)
    list(APPEND _fg_core_sources ${_fg_sources_${_m}})
  endif()
endforeach()
set_property(GLOBAL PROPERTY FUNKGUI_ALL_SOURCES "${_fg_all_sources}")

# JUCE module links of the library targets. A consumer gets the modules themselves (so FunkGui compiles with the
# consumer's JUCE configuration, 02 §1.3); FunkGui's own tools and tests (FUNKGUI_PRECOMPILED_JUCE) get FunkGuiJuce.
set(_fg_precompiled "$<BOOL:$<TARGET_PROPERTY:FUNKGUI_PRECOMPILED_JUCE>>")
function(_funkgui_link_juce target)
  if(NOT FUNKGUI_WITH_JUCE)
    return()                                         # v0.12.0: no JUCE under this build
  endif()
  foreach(_mod IN LISTS ARGN)
    target_link_libraries(${target} INTERFACE $<$<NOT:${_fg_precompiled}>:juce::${_mod}>)
  endforeach()
  target_link_libraries(${target} INTERFACE $<${_fg_precompiled}:FunkGuiJuce>)
endfunction()

#=======================================================================================================================
# FunkGuiFonts: the bundled face and its licence as binary data (02 §1.6). BundledFont.h names the symbols.
#
# FUNKGUI_WITH_JUCE=OFF (v0.12.0): the same target, header and symbols without juce_add_binary_data
# (cmake/FunkGuiEmbed.cmake, run at build time), plus funkguifonts::FunkGuiAtlasmacos_bin: the committed bake of the
# atlas, fonts/FunkGuiAtlas-macos.bin, which FontService adopts where nothing can bake (src/text/FontService.cpp;
# tools/AtlasBlob.cpp writes the file and fg.font.baked holds it to macOS's live bake). A JUCE build bakes at run time
# and does not carry the blob.
#=======================================================================================================================
if(FUNKGUI_WITH_JUCE)
  juce_add_binary_data(FunkGuiFonts
      HEADER_NAME FunkGuiFonts.h
      NAMESPACE   funkguifonts
      SOURCES     ${PROJECT_SOURCE_DIR}/fonts/JetBrainsMono-Regular-subset.ttf
                  ${PROJECT_SOURCE_DIR}/fonts/JetBrainsMono-LICENSE.txt)
else()
  set(_fg_fonts_dir ${FunkGui_BINARY_DIR}/funkgui-fonts)
  set(_fg_fonts_files
      JetBrainsMonoRegularsubset_ttf=${PROJECT_SOURCE_DIR}/fonts/JetBrainsMono-Regular-subset.ttf
      JetBrainsMonoLICENSE_txt=${PROJECT_SOURCE_DIR}/fonts/JetBrainsMono-LICENSE.txt
      FunkGuiAtlasmacos_bin=${PROJECT_SOURCE_DIR}/fonts/FunkGuiAtlas-macos.bin)
  set(_fg_fonts_inputs "")
  foreach(_entry IN LISTS _fg_fonts_files)
    string(REGEX REPLACE "^[^=]+=" "" _file "${_entry}")
    if(NOT EXISTS "${_file}")
      message(FATAL_ERROR "FunkGui: missing ${_file} (the atlas blob is written by `FunkGuiAtlasBlob write` on macOS)")
    endif()
    list(APPEND _fg_fonts_inputs "${_file}")
  endforeach()
  list(JOIN _fg_fonts_files "|" _fg_fonts_arg)
  file(MAKE_DIRECTORY ${_fg_fonts_dir})
  add_custom_command(OUTPUT ${_fg_fonts_dir}/FunkGuiFonts.h ${_fg_fonts_dir}/FunkGuiFonts.cpp
    COMMAND ${CMAKE_COMMAND} -DFUNKGUI_EMBED_OUT=${_fg_fonts_dir} -DFUNKGUI_EMBED_NAME=FunkGuiFonts
            -DFUNKGUI_EMBED_NAMESPACE=funkguifonts "-DFUNKGUI_EMBED_FILES=${_fg_fonts_arg}"
            -P ${PROJECT_SOURCE_DIR}/cmake/FunkGuiEmbed.cmake
    DEPENDS ${_fg_fonts_inputs} ${PROJECT_SOURCE_DIR}/cmake/FunkGuiEmbed.cmake
    COMMENT "FunkGui: embedding the bundled face and the baked atlas"
    VERBATIM)
  add_library(FunkGuiFonts STATIC ${_fg_fonts_dir}/FunkGuiFonts.cpp ${_fg_fonts_dir}/FunkGuiFonts.h)
  target_include_directories(FunkGuiFonts PUBLIC ${_fg_fonts_dir})
  target_compile_features(FunkGuiFonts PRIVATE cxx_std_20)
endif()
# juce_add_binary_data makes a STATIC library with default visibility; linked into a plug-in, its funkguifonts::
# symbols (the font arrays, getNamedResource, ...) would be exported, and release.sh's `nm -gU` check (03 §5, K2 #26f)
# would fail. Hidden, like bgfx, bx and bimg (S0 review R-G1 #2).
set_target_properties(FunkGuiFonts PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

#=======================================================================================================================
# FunkGuiJuce: FunkGui's own tools and tests share one compile of the JUCE modules FunkGuiCore/FunkGuiGpu need (the
# machine budget of 03 §2.11: one JUCE compile per build directory, not one per executable). Internal, never linked
# by a consumer's product; EXCLUDE_FROM_ALL.
#=======================================================================================================================
if(FUNKGUI_WITH_JUCE AND (FUNKGUI_BUILD_TOOLS OR FUNKGUI_BUILD_TESTS))
  add_library(FunkGuiJuce STATIC EXCLUDE_FROM_ALL)
  target_link_libraries(FunkGuiJuce PRIVATE juce::juce_gui_basics juce::juce_data_structures juce::juce_audio_processors)
  target_compile_definitions(FunkGuiJuce PRIVATE JUCE_STANDALONE_APPLICATION=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
  target_compile_options(FunkGuiJuce PRIVATE ${_fg_fp_contract_off})
  target_compile_features(FunkGuiJuce PUBLIC cxx_std_20)
  # Consumers compile against exactly the module configuration the archive was built with. SYSTEM: the re-exported
  # JUCE include directories stay system headers for FunkGui's -Werror sources.
  target_include_directories(FunkGuiJuce INTERFACE $<TARGET_PROPERTY:FunkGuiJuce,INCLUDE_DIRECTORIES>)
  target_compile_definitions(FunkGuiJuce INTERFACE $<TARGET_PROPERTY:FunkGuiJuce,COMPILE_DEFINITIONS>)
  set_target_properties(FunkGuiJuce PROPERTIES SYSTEM TRUE)
endif()

#=======================================================================================================================
# FunkGuiCore (FunkGui::core): CPU only, no bgfx, no Objective-C (02 §1.2)
#=======================================================================================================================
add_library(FunkGuiCore INTERFACE)
add_library(FunkGui::core ALIAS FunkGuiCore)
target_sources(FunkGuiCore INTERFACE ${_fg_core_sources})
target_include_directories(FunkGuiCore INTERFACE ${PROJECT_SOURCE_DIR}/include)
target_compile_features(FunkGuiCore INTERFACE cxx_std_20)
_funkgui_link_juce(FunkGuiCore juce_gui_basics juce_data_structures juce_audio_processors)
target_link_libraries(FunkGuiCore INTERFACE FunkGuiFonts)
# FUNKGUI_HAS_JUCE (v0.12.0; include/funkgui/core/HasJuce.h), beside FunkGuiGpu's FUNKGUI_HAS_BGFX: 1 with JUCE, 0
# for the JUCE-free core.
if(FUNKGUI_WITH_JUCE)
  target_compile_definitions(FunkGuiCore INTERFACE FUNKGUI_HAS_JUCE=1)
else()
  target_compile_definitions(FunkGuiCore INTERFACE FUNKGUI_HAS_JUCE=0)
endif()
# F1: funkgui::version() (core/Version.h) answers project(FunkGui VERSION ...), which src/core/Version.cpp reads from
# FUNKGUI_VERSION_STRING.
target_compile_definitions(FunkGuiCore INTERFACE "FUNKGUI_VERSION_STRING=\"${FUNKGUI_VERSION}\"")

# v0.29.0: the licences of the vendored code FunkGui::core compiles in every configuration (third_party/README.md:
# stb_image and stb_truetype under stb/LICENSE, nanosvg under nanosvg/LICENSE.txt), staged beside bgfx's as
# <name>-LICENSE.txt. They are FUNKGUI_LICENCE_FILES in a build without bgfx; the bgfx block below puts its own first.
set(_fg_core_licences "")
foreach(_pair stb=stb/LICENSE nanosvg=nanosvg/LICENSE.txt)
  string(REPLACE "=" ";" _pair "${_pair}")
  list(GET _pair 0 _name)
  list(GET _pair 1 _rel)
  if(NOT EXISTS "${PROJECT_SOURCE_DIR}/third_party/${_rel}")
    message(FATAL_ERROR "FunkGui: missing licence ${PROJECT_SOURCE_DIR}/third_party/${_rel}")
  endif()
  configure_file("${PROJECT_SOURCE_DIR}/third_party/${_rel}" "${FUNKGUI_GENERATED_DIR}/licences/${_name}-LICENSE.txt"
                 COPYONLY)
  list(APPEND _fg_core_licences "${FUNKGUI_GENERATED_DIR}/licences/${_name}-LICENSE.txt")
endforeach()
set_property(GLOBAL PROPERTY FUNKGUI_LICENCE_FILES "${_fg_core_licences}")

#=======================================================================================================================
# FunkGuiGpu (FunkGui::gpu), FunkGuiShaders, licences: only with bgfx (02 §1.2, §1.5, §1.6)
#=======================================================================================================================
if(FUNKGUI_WITH_BGFX)
  set(_fg_out ${FUNKGUI_GENERATED_DIR}/funkgui/shaders)
  file(MAKE_DIRECTORY ${_fg_out})
  if(FUNKGUI_SHADERC)
    set(_fg_shaderc "${FUNKGUI_SHADERC}")
    set(_fg_shaderc_dep "${FUNKGUI_SHADERC}")     # a replaced prebuilt binary recompiles the shaders
  else()
    set(_fg_shaderc "$<TARGET_FILE:shaderc>")
    set(_fg_shaderc_dep shaderc)
  endif()
  # HR's hrvb_compile_shader (HR CMakeLists.txt:328-344), generalised, embedded with --bin2c as <name>.<ext>.h holding
  # <name>_<ext>. Every profile on every host (v0.11.0): shaderc's output depends on the pinned bgfx only, not on the
  # host (the Metal pair compiled on Linux is byte for byte the pair compiled on macOS), so fg.shader.hash has one set
  # of golden rows everywhere. BgfxContext.cpp includes its platform's pair: Metal on macOS, SPIR-V (Vulkan) on Linux,
  # Direct3D 11 bytecode on Windows (v0.24.0), which shaderc compiles on a Windows host alone (HLSL through the
  # system's d3dcompiler_47.dll): the dx11 headers exist in Windows builds only, and no test includes them.
  set(_fg_profiles mtl=osx:metal spv=linux:spirv)
  if(WIN32)
    list(APPEND _fg_profiles dx11=windows:s_5_0)
  endif()
  set(_fg_shader_headers "")
  # <name>=<type>=<source>=<varyings>: <source> compiled with shaders/<varyings>.sc into <name>.<ext>.h. v0.19.0 added
  # vs_custom, the vertex half of every custom program (include/funkgui/gpu/ShaderLibrary.h), whose varyings are
  # the ones a host compiles its fragment shader with; and, for FunkGui's own tests, fs_custom_test: the prelude a host
  # puts in front of its main() (shaders/fs_custom_prelude.sc) and test/shaders/fs_custom_test.main.sc, joined at
  # configure time, a fragment shader built exactly as a host builds one at run time. vs_ui and fs_ui are compiled as
  # they always were.
  # v0.20.0 added fs_image (Canvas::image's fragment shader, linked with vs_custom: canvas/PrimList.h ImageDraw).
  # 0.25.0 added a second test program, fs_texture_test (test/shaders/fs_texture_test.main.sc: custom shaders'
  # samplers, fg.shader.texture and fg.shader.sampler), built the same way.
  # v0.29.0 added fs_gradient (Canvas::gradient's fragment shader, linked with vs_custom: canvas/PrimList.h
  # GradientDraw), and the batched gradient program, vs_gradient_batch with fs_gradient_batch (a run of gradient draws
  # in one instanced call: src/gpu/GradientGpu.h), compiled with shaders/varying_gradient_batch.def.sc.
  # v0.26.0 added vs_ui_inst (the UI program's instanced vertex shader, linked with fs_ui: gpu/BgfxContext.h), compiled
  # with shaders/varying_inst.def.sc, which declares vs_ui's varyings and the instance data i_data0..i_data4.
  set(_fg_shader_list vs_ui=vertex=${PROJECT_SOURCE_DIR}/shaders/vs_ui.sc=varying.def
                      fs_ui=fragment=${PROJECT_SOURCE_DIR}/shaders/fs_ui.sc=varying.def
                      vs_ui_inst=vertex=${PROJECT_SOURCE_DIR}/shaders/vs_ui_inst.sc=varying_inst.def
                      vs_custom=vertex=${PROJECT_SOURCE_DIR}/shaders/vs_custom.sc=varying_custom.def
                      fs_image=fragment=${PROJECT_SOURCE_DIR}/shaders/fs_image.sc=varying_custom.def
                      fs_gradient=fragment=${PROJECT_SOURCE_DIR}/shaders/fs_gradient.sc=varying_custom.def
                      vs_gradient_batch=vertex=${PROJECT_SOURCE_DIR}/shaders/vs_gradient_batch.sc=varying_gradient_batch.def
                      fs_gradient_batch=fragment=${PROJECT_SOURCE_DIR}/shaders/fs_gradient_batch.sc=varying_gradient_batch.def)
  if(FUNKGUI_BUILD_TESTS)
    foreach(_fg_test_name IN ITEMS fs_custom_test fs_texture_test)
      set(_fg_test_sc ${FunkGui_BINARY_DIR}/funkgui-test-shaders/${_fg_test_name}.sc)
      set(_fg_test_parts ${PROJECT_SOURCE_DIR}/shaders/fs_custom_prelude.sc
                         ${PROJECT_SOURCE_DIR}/test/shaders/${_fg_test_name}.main.sc)
      set(_fg_test_text "")
      foreach(_part IN LISTS _fg_test_parts)
        file(READ "${_part}" _fg_part_text)
        string(APPEND _fg_test_text "${_fg_part_text}")
      endforeach()
      file(WRITE "${_fg_test_sc}.new" "${_fg_test_text}")
      configure_file("${_fg_test_sc}.new" "${_fg_test_sc}" COPYONLY)    # rewritten only when it changes
      set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_fg_test_parts})
      list(APPEND _fg_shader_list ${_fg_test_name}=fragment=${_fg_test_sc}=varying_custom.def)
    endforeach()
  endif()
  foreach(_shader IN LISTS _fg_shader_list)
    string(REPLACE "=" ";" _shader "${_shader}")
    list(GET _shader 0 _name)
    list(GET _shader 1 _type)
    list(GET _shader 2 _source)
    list(GET _shader 3 _varyings)
    foreach(_p IN LISTS _fg_profiles)
      string(REGEX MATCH "^([a-z0-9]+)=([a-z]+):([a-z0-9_]+)$" _ok "${_p}")
      set(_ext ${CMAKE_MATCH_1})
      set(_platform ${CMAKE_MATCH_2})
      set(_profile ${CMAKE_MATCH_3})
      add_custom_command(OUTPUT ${_fg_out}/${_name}.${_ext}.h
        COMMAND ${_fg_shaderc} -f ${_source} -o ${_fg_out}/${_name}.${_ext}.h
                --type ${_type} --platform ${_platform} -p ${_profile}
                --varyingdef ${PROJECT_SOURCE_DIR}/shaders/${_varyings}.sc
                -i ${_fg_bgfx_src}/bgfx/src --bin2c ${_name}_${_ext}
        DEPENDS ${_fg_shaderc_dep} ${_source} ${PROJECT_SOURCE_DIR}/shaders/${_varyings}.sc
        COMMENT "FunkGui shaderc: ${_name}.sc -> ${_profile}"
        VERBATIM)
      list(APPEND _fg_shader_headers ${_fg_out}/${_name}.${_ext}.h)
    endforeach()
  endforeach()
  add_custom_target(FunkGuiShaders DEPENDS ${_fg_shader_headers})

  # <funkgui/shaders/custom.text.h> (v0.19.0): what a host compiles a custom fragment shader with, as text
  # (gpu/ShaderLibrary.h): shaders/varying_custom.def.sc, shaders/fs_custom_prelude.sc and the pinned bgfx's
  # src/bgfx_shader.sh, each a raw string literal holding the file byte for byte. Written at configure time, and only
  # when its content changes.
  set(_fg_text_delim "FUNKGUI_SC")
  set(_fg_custom_texts varying_custom_def=${PROJECT_SOURCE_DIR}/shaders/varying_custom.def.sc
                       fs_custom_prelude=${PROJECT_SOURCE_DIR}/shaders/fs_custom_prelude.sc
                       bgfx_shader_sh=${_fg_bgfx_src}/bgfx/src/bgfx_shader.sh)
  set(_fg_custom_h "#pragma once\n\n// Generated by FunkGui's cmake/FunkGuiTargets.cmake at configure time from ")
  string(APPEND _fg_custom_h "shaders/varying_custom.def.sc,\n// shaders/fs_custom_prelude.sc and bgfx's ")
  string(APPEND _fg_custom_h "src/bgfx_shader.sh: do not edit. Read through gpu/ShaderLibrary.h.\n\n")
  string(APPEND _fg_custom_h "namespace funkgui::shaders::text\n{\n")
  foreach(_entry IN LISTS _fg_custom_texts)
    string(REGEX MATCH "^([a-z_]+)=(.+)$" _ok "${_entry}")
    set(_sym ${CMAKE_MATCH_1})
    set(_file ${CMAKE_MATCH_2})
    if(NOT EXISTS "${_file}")
      message(FATAL_ERROR "FunkGui: missing ${_file}")
    endif()
    file(READ "${_file}" _fg_text)
    string(FIND "${_fg_text}" ")${_fg_text_delim}\"" _at)
    if(NOT _at EQUAL -1)
      message(FATAL_ERROR "FunkGui: ${_file} holds the raw string delimiter ${_fg_text_delim}")
    endif()
    string(APPEND _fg_custom_h "    inline constexpr char ${_sym}[] = R\"${_fg_text_delim}(")
    string(APPEND _fg_custom_h "${_fg_text})${_fg_text_delim}\";\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_file}")
  endforeach()
  string(APPEND _fg_custom_h "}\n")
  file(WRITE "${_fg_out}/custom.text.h.new" "${_fg_custom_h}")
  configure_file("${_fg_out}/custom.text.h.new" "${_fg_out}/custom.text.h" COPYONLY)

  # <funkgui/shaders/shaderc_stamp.h>: the stamp of the shaderc in use (cmake/FunkGuiDeps.cmake) and the one the pin
  # requires, which fg.shader.hash compares in a spec row: a shaderc from another bgfx fails that test instead of
  # showing as a hash DRIFT candidate (03 §2.5; R-G1 #9). Rewritten only when its content changes.
  string(REPLACE "\\" "\\\\" _fg_stamp_c "${FUNKGUI_SHADERC_STAMP}")
  string(REPLACE "\"" "\\\"" _fg_stamp_c "${_fg_stamp_c}")
  file(CONFIGURE OUTPUT ${_fg_out}/shaderc_stamp.h CONTENT [=[
#pragma once
// Generated by FunkGui's cmake/FunkGuiTargets.cmake at configure time; do not edit.
#define FUNKGUI_SHADERC_STAMP "@_fg_stamp_c@"
#define FUNKGUI_SHADERC_PIN_STAMP "bgfx.cmake @FUNKGUI_BGFX_SHA@"
]=] @ONLY)

  # Third-party licences, staged from the bgfx sources in use (never copied from HR; K1 #16). They come first in
  # FUNKGUI_LICENCE_FILES, then the vendored ones of FunkGui::core (_fg_core_licences, above).
  set(_fg_licences "")
  foreach(_pair bgfx=bgfx/LICENSE bx=bx/LICENSE bimg=bimg/LICENSE bgfx.cmake=LICENSE)
    string(REPLACE "=" ";" _pair "${_pair}")
    list(GET _pair 0 _name)
    list(GET _pair 1 _rel)
    if(NOT EXISTS "${_fg_bgfx_src}/${_rel}")
      message(FATAL_ERROR "FunkGui: missing licence ${_fg_bgfx_src}/${_rel}")
    endif()
    configure_file("${_fg_bgfx_src}/${_rel}" "${FUNKGUI_GENERATED_DIR}/licences/${_name}-LICENSE.txt" COPYONLY)
    list(APPEND _fg_licences "${FUNKGUI_GENERATED_DIR}/licences/${_name}-LICENSE.txt")
  endforeach()
  set_property(GLOBAL PROPERTY FUNKGUI_LICENCE_FILES "${_fg_licences};${_fg_core_licences}")

  add_library(FunkGuiGpu INTERFACE)
  add_library(FunkGui::gpu ALIAS FunkGuiGpu)
  target_sources(FunkGuiGpu INTERFACE ${_fg_sources_gpu})
  target_include_directories(FunkGuiGpu INTERFACE ${FUNKGUI_GENERATED_DIR})
  target_link_libraries(FunkGuiGpu INTERFACE FunkGuiCore bgfx bx bimg)
  _funkgui_link_juce(FunkGuiGpu juce_audio_processors)
  target_compile_definitions(FunkGuiGpu INTERFACE
      FUNKGUI_HAS_BGFX=1
      "FUNKGUI_TRANSIENT_VB_BYTES=(${FUNKGUI_TRANSIENT_VB_MIB}<<20)")
endif()

#=======================================================================================================================
# FunkPresets (FunkGui::presets): the placeholder until src/presets/ has sources (G8), then the real target, the only
# one that links SQLite (02 §1.2)
#=======================================================================================================================
if(FUNKGUI_WITH_PRESETS)
  add_library(FunkPresets INTERFACE)
  add_library(FunkGui::presets ALIAS FunkPresets)
  if(_fg_sources_presets)
    target_sources(FunkPresets INTERFACE ${_fg_sources_presets})
    target_include_directories(FunkPresets INTERFACE ${PROJECT_SOURCE_DIR}/include)
    target_compile_features(FunkPresets INTERFACE cxx_std_20)
    _funkgui_link_juce(FunkPresets juce_audio_processors juce_data_structures)
    if(WIN32)
      # Windows' own SQLite (winsqlite3) and Normaliz, as HR's preset layer used; Sqlite.h switches on FUNKGUI_WINSQLITE
      # (v0.8.1; untested on Windows by FunkGui's own CI, which is macOS-only).
      target_link_libraries(FunkPresets INTERFACE winsqlite3 Normaliz)
      target_compile_definitions(FunkPresets INTERFACE FUNKGUI_WINSQLITE=1)
    else()
      # FindSQLite3 names its target SQLite::SQLite3 up to CMake 4.2 and SQLite3::SQLite3 from 4.3 (which keeps the old
      # name as a deprecated alias): link whichever this CMake defines (v0.11.1; Ubuntu 24.04's runner has CMake 3.31).
      find_package(SQLite3 REQUIRED)
      if(TARGET SQLite3::SQLite3)
        target_link_libraries(FunkPresets INTERFACE SQLite3::SQLite3)
      else()
        target_link_libraries(FunkPresets INTERFACE SQLite::SQLite3)
      endif()
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
      # The key fold on Linux (src/presets/Platform.cpp, v0.11.0): GLib's Unicode case fold and normalisation, the
      # counterpart of CoreFoundation's CFStringFold on macOS. GLOBAL: the consumer's targets link it.
      find_package(PkgConfig REQUIRED)
      pkg_check_modules(FUNKGUI_GLIB REQUIRED IMPORTED_TARGET GLOBAL glib-2.0)
      target_link_libraries(FunkPresets INTERFACE PkgConfig::FUNKGUI_GLIB)
    endif()
  endif()
endif()

#=======================================================================================================================
# FunkGuiWeb (FunkGui::web, v0.12.0): the WebGL2 sink over the JUCE-free core, the browser's counterpart of
# FunkGui::gpu. Emscripten only (FunkGui's own `web` preset, or a consumer on Emscripten's toolchain; JUCE is never
# under it, see the top-level CMakeLists.txt). INTERFACE, like the other library targets: its sources compile in the
# consumer, which links with WebGL2 and nothing older and without the get-proc-address tables (the sink calls
# Emscripten's GLES3 bindings directly). The shader text is generated before any consumer compiles: a dependency of an
# INTERFACE library is followed by whatever links it.
#=======================================================================================================================
if(EMSCRIPTEN)
  add_library(FunkGuiWeb INTERFACE)
  add_library(FunkGui::web ALIAS FunkGuiWeb)
  target_sources(FunkGuiWeb INTERFACE ${_fg_sources_web})
  target_include_directories(FunkGuiWeb INTERFACE ${FUNKGUI_GENERATED_DIR})
  target_link_libraries(FunkGuiWeb INTERFACE FunkGuiCore)
  target_link_options(FunkGuiWeb INTERFACE -sMIN_WEBGL_VERSION=2 -sMAX_WEBGL_VERSION=2 -sGL_ENABLE_GET_PROC_ADDRESS=0)
  add_dependencies(FunkGuiWeb FunkGuiShaderText)
endif()

#=======================================================================================================================
# FunkGuiDesktop (FunkGui::desktop, v0.28.0): the host of a Panel in an SDL3 window with no JUCE under it
# (include/funkgui/desktop/DesktopHost.h), over FunkGui::gpu. Only with FUNKGUI_WITH_DESKTOP, which the top-level
# CMakeLists.txt holds to FUNKGUI_WITH_BGFX=ON and FUNKGUI_WITH_JUCE=OFF. INTERFACE, like the other library targets:
# its sources compile in the consumer, which calls funkgui_configure_product() and funkgui_compile_shaders() as any
# GPU consumer does. It defines the three functions of gpu/NativeSurface.h that BgfxContext calls (nativeDisplay,
# retainRenderView, releaseRenderView), which is why it and JUCE's render views exclude each other.
#=======================================================================================================================
if(FUNKGUI_WITH_DESKTOP)
  add_library(FunkGuiDesktop INTERFACE)
  add_library(FunkGui::desktop ALIAS FunkGuiDesktop)
  target_sources(FunkGuiDesktop INTERFACE ${_fg_sources_desktop})
  target_link_libraries(FunkGuiDesktop INTERFACE FunkGuiGpu SDL3::SDL3)
  target_compile_definitions(FunkGuiDesktop INTERFACE FUNKGUI_HAS_DESKTOP=1)
endif()

# FunkGui (umbrella): FunkGuiCore, plus FunkGuiGpu when enabled. (FunkGui::web is linked by name: its link options
# are a browser's, and FunkGui's own wasm tests run under node. FunkGui::desktop is linked by name too.)
add_library(FunkGui INTERFACE)
target_link_libraries(FunkGui INTERFACE FunkGuiCore)
if(TARGET FunkGuiGpu)
  target_link_libraries(FunkGui INTERFACE FunkGuiGpu)
endif()

#=======================================================================================================================
# FunkGuiCoreCheck (v0.12.0): FunkGui's own build without JUCE compiles every core source once, as a static library in
# `all`, under FunkGui's warnings (-Werror): the proof that the core needs no JUCE, on the host compiler (the `nojuce`
# preset) and under Emscripten (the `web` preset), whatever tools and tests are built. Under Emscripten it compiles
# FunkGui::web's sources as well. Top level only; never a consumer's.
#=======================================================================================================================
if(PROJECT_IS_TOP_LEVEL AND NOT FUNKGUI_WITH_JUCE)
  add_library(FunkGuiCoreCheck STATIC)
  target_link_libraries(FunkGuiCoreCheck PRIVATE FunkGui::core)
  if(TARGET FunkGuiWeb)
    target_link_libraries(FunkGuiCoreCheck PRIVATE FunkGui::web)
  endif()
  funkgui_configure_product(FunkGuiCoreCheck PRODUCT FunkGui OBJC_PREFIX FunkGui ENV_PREFIX FUNKGUI_
                            PREFS_FOLDER FunkGui)
  _funkgui_internal_target(FunkGuiCoreCheck)
endif()

#=======================================================================================================================
# Tools (02 §1.2; K2 #26d): every tools/*.cpp is a tool target, every tools/*/CMakeLists.txt a subdirectory
#=======================================================================================================================
if(FUNKGUI_BUILD_TOOLS)
  file(GLOB _fg_tool_sources CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tools/*.cpp)
  foreach(_src IN LISTS _fg_tool_sources)
    get_filename_component(_stem "${_src}" NAME_WE)
    if(_stem STREQUAL "FrameRender")
      set(_tool funkgui_framerender)                        # 03's name (verify-gui-live, the DoD's PNGs)
    else()
      set(_tool FunkGui${_stem})
    endif()
    set(_extra "")
    if(_stem STREQUAL "GalleryProbe")                       # the gallery sections live under test/gallery (G3)
      file(GLOB _extra CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/test/gallery/*.cpp)
    endif()
    # Windows (v0.28.0, FunkGui's own build there): a tool whose source calls POSIX's open_memstream, which Windows'
    # C runtime does not have, is not defined (FunkGuiGalleryProbe: its dump round trip writes into memory through
    # it). Its name goes to FUNKGUI_UNAVAILABLE_TOOLS, which test/CMakeLists.txt reads to skip its tests.
    if(WIN32)
      file(STRINGS "${_src}" _fg_tool_posix LIMIT_COUNT 1 REGEX "open_memstream[ \t]*\\(")
      if(_fg_tool_posix)
        message(STATUS "FunkGui: tool ${_tool} needs POSIX's open_memstream (this is Windows); not defined")
        set_property(GLOBAL APPEND PROPERTY FUNKGUI_UNAVAILABLE_TOOLS ${_tool})
        continue()
      endif()
    endif()
    funkgui_add_tool(${_tool} SOURCES ${_src} ${_extra})
  endforeach()
  file(GLOB _fg_tool_dirs CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/tools/*/CMakeLists.txt)
  foreach(_cml IN LISTS _fg_tool_dirs)
    get_filename_component(_dir "${_cml}" DIRECTORY)
    # v0.28.0: a tool directory whose CMakeLists.txt calls one of JUCE's juce_add_* commands is not added without
    # JUCE (tools/GalleryApp: its own check is for bgfx, which before v0.28.0 was never there without JUCE).
    if(NOT FUNKGUI_WITH_JUCE)
      file(STRINGS "${_cml}" _fg_tool_juce LIMIT_COUNT 1 REGEX "^[ \t]*juce_add_[a-z_]+\\(")
      if(_fg_tool_juce)
        get_filename_component(_fg_tool_name "${_dir}" NAME)
        message(STATUS "FunkGui: tools/${_fg_tool_name} needs JUCE (FUNKGUI_WITH_JUCE is OFF); not added")
        continue()
      endif()
    endif()
    add_subdirectory(${_dir})
  endforeach()
  get_property(_fg_tools GLOBAL PROPERTY FUNKGUI_TOOL_TARGETS)
  add_custom_target(funkgui_tools)
  if(_fg_tools)
    add_dependencies(funkgui_tools ${_fg_tools})
  endif()
endif()
