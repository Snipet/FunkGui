# FunkGui: an SDF/bgfx GUI library for JUCE plug-ins, consumed by FetchContent at a pinned tag. The design is
# FCompressor's docs/design/02-funkgui-and-ui.md Part 1 and 03-build-verify-process.md §1.2, §3.2. This file and
# cmake/ are written once (task G1, Sprint 0) and are not edited afterwards: sources, tools and tests are found by
# per-directory globs and self-registration, so later work adds files only (SPRINTS.md D18).
cmake_minimum_required(VERSION 3.30)

# Top-level builds only (FunkGui's own tools and tests): the deployment target must precede project(), and a consumer
# sets its own (HR CMakeLists.txt:133, 03 §2.1). Guarded so that a consumer's cache is never written from here.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "Minimum macOS")
  # Web (v0.12.0; the `web` preset): FunkGui's own Emscripten build of the JUCE-free core. The toolchain file has to be
  # chosen before project(); where the caller gave none it is Emscripten's own, found through em-config (on PATH with
  # Homebrew's emscripten and with an activated emsdk alike), so the preset needs no environment variable. A consumer
  # chooses its own toolchain: this option exists only at top level.
  option(FUNKGUI_WEB "FunkGui's own build for the browser: Emscripten's toolchain, FUNKGUI_WITH_JUCE=OFF" OFF)
  if(FUNKGUI_WEB AND NOT CMAKE_TOOLCHAIN_FILE)
    find_program(FUNKGUI_EM_CONFIG em-config)
    if(NOT FUNKGUI_EM_CONFIG)
      message(FATAL_ERROR "FunkGui: FUNKGUI_WEB needs Emscripten (em-config is not on PATH): install it (brew install "
                          "emscripten, or emsdk) or pass -DCMAKE_TOOLCHAIN_FILE")
    endif()
    execute_process(COMMAND ${FUNKGUI_EM_CONFIG} EMSCRIPTEN_ROOT OUTPUT_VARIABLE _fg_em_root
                    OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _fg_em_rc)
    if(NOT _fg_em_rc EQUAL 0 OR NOT EXISTS "${_fg_em_root}/cmake/Modules/Platform/Emscripten.cmake")
      message(FATAL_ERROR "FunkGui: `em-config EMSCRIPTEN_ROOT` gave '${_fg_em_root}', which has no "
                          "cmake/Modules/Platform/Emscripten.cmake")
    endif()
    set(CMAKE_TOOLCHAIN_FILE "${_fg_em_root}/cmake/Modules/Platform/Emscripten.cmake" CACHE FILEPATH
        "Emscripten's CMake toolchain file (from em-config EMSCRIPTEN_ROOT)")
  endif()
  # Linux (v0.11.0): Clang, as on macOS, unless the caller chose a compiler (-DCMAKE_CXX_COMPILER, or CC/CXX).
  if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND NOT FUNKGUI_WEB AND NOT DEFINED CMAKE_CXX_COMPILER
     AND NOT DEFINED ENV{CXX})
    set(CMAKE_C_COMPILER clang)
    set(CMAKE_CXX_COMPILER clang++)
  endif()
  # Windows (v0.28.0, FunkGui's own build there: the `desktop` preset): clang-cl, the compiler FunkGui's consumers
  # build it with on Windows, unless the caller chose one. From an "x64 Native Tools" prompt of a Visual Studio with
  # its "C++ Clang tools for Windows".
  if(CMAKE_HOST_WIN32 AND NOT FUNKGUI_WEB AND NOT DEFINED CMAKE_CXX_COMPILER AND NOT DEFINED ENV{CXX})
    set(CMAKE_C_COMPILER clang-cl)
    set(CMAKE_CXX_COMPILER clang-cl)
  endif()
endif()

project(FunkGui VERSION 0.28.0 LANGUAGES C CXX)       # VERSION changes only in tagging commits (02 §1.10)

# project() variables do not reach the parent scope; the consumer reads this (02 §1.7).
set(FUNKGUI_VERSION ${PROJECT_VERSION} CACHE INTERNAL "FunkGui version")

if(PROJECT_IS_TOP_LEVEL)
  set(CMAKE_CXX_STANDARD 20)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
  if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
  endif()
  set(FUNKGUI_SHADERC "" CACHE FILEPATH "Prebuilt shaderc (empty: the stamped one in FUNKGUI_DEPS_DIR, or build it)")
  # No C++20 modules anywhere: without this, Ninja and a Clang with clang-scan-deps (Linux) scan every source twice.
  set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
  include(${PROJECT_SOURCE_DIR}/cmake/FunkGuiPlatform.cmake)
  if(WIN32)
    funkgui_windows_build_defaults()                 # v0.28.0: before any target, the fetched dependencies' included
  endif()
endif()

# ---- Options (02 §1.7). A consumer sets them as NORMAL variables before FetchContent_MakeAvailable (CMP0077). --------
option(FUNKGUI_WITH_JUCE        "JUCE under FunkGui (OFF: a JUCE-free FunkGui::core; no gpu, no presets)"   ON)
option(FUNKGUI_WITH_BGFX        "FunkGui::gpu, shaders and bgfx (OFF: headless, FunkGui = FunkGuiCore)" ON)
option(FUNKGUI_WITH_PRESETS     "FunkGui::presets (FunkPresets; SQLite once it has sources)"                 ON)
option(FUNKGUI_WITH_DESKTOP     "FunkGui::desktop: a Panel in an SDL3 window, no JUCE (needs FUNKGUI_WITH_BGFX)" OFF)
option(FUNKGUI_HARNESS_ONLY     "Define only FunkGui::harness and never require JUCE (DSP-only consumers)"   OFF)
option(FUNKGUI_BUILD_TOOLS      "Tool targets (EXCLUDE_FROM_ALL; FCompressor sets ON, K2 #26d)"    ${PROJECT_IS_TOP_LEVEL})
option(FUNKGUI_BUILD_TESTS      "FunkGui's own fg.* CTest suite (02 §3.11)"                        ${PROJECT_IS_TOP_LEVEL})
option(FUNKGUI_ALLOW_OTHER_JUCE "Downgrade the JUCE 8.0.4 check to a warning"                                OFF)
option(FUNKGUI_WERROR           "-Werror on FunkGui's own sources in FunkGui's own tools and tests"          ON)
set(FUNKGUI_TRANSIENT_VB_MIB 32 CACHE STRING "bgfx transient vertex buffer, MiB (FUNKGUI_TRANSIENT_VB_BYTES, 02 §4.5)")
# FUNKGUI_SHADERC (02 §1.7): path to a prebuilt shaderc; a consumer sets it as a normal variable (03 §2.5).

if(NOT FUNKGUI_TRANSIENT_VB_MIB MATCHES "^[1-9][0-9]*$")
  message(FATAL_ERROR "FunkGui: FUNKGUI_TRANSIENT_VB_MIB must be a positive integer, not '${FUNKGUI_TRANSIENT_VB_MIB}'")
endif()
if(FUNKGUI_HARNESS_ONLY)
  set(FUNKGUI_BUILD_TOOLS OFF)                       # tools need JUCE
endif()

# FUNKGUI_WITH_JUCE=OFF (v0.12.0): FunkGui::core with no JUCE under it, for a host that is not a JUCE plug-in (the
# browser: the `web` preset and FCompressor's web build) and, natively, the `nojuce` preset that keeps that core honest
# on the host compiler. What needs JUCE is not there: FunkGui::presets (juce::ValueTree and File in its API), the
# sources under src/juce/ (src/nojuce/ holds their counterparts), and every tool and test that includes JUCE.
# FunkGuiFonts embeds the face and the committed bake of the atlas without juce_add_binary_data, and FunkGui::core
# defines FUNKGUI_HAS_JUCE=0. The default, ON, is every build there was before: the same targets, flags and sources,
# plus FUNKGUI_HAS_JUCE=1. NORMAL variables, as above: they shadow the cache options for this configure only.
#
# v0.28.0: FUNKGUI_WITH_BGFX=ON with FUNKGUI_WITH_JUCE=OFF is a valid combination on macOS, Linux and Windows.
# FunkGui::gpu then holds what names no JUCE symbol (BgfxContext, BgfxSink, ShaderLibrary, the image program, GpuInfo
# and the shaders: cmake/FunkGuiTargets.cmake lists the files), and what binds it to JUCE (EditorHost, FramePump, the
# render views, GpuPicture, the accessibility bridge) is left out. Before v0.28.0 bgfx was turned off whenever JUCE
# was; so a native JUCE-free build that wants no GPU now says FUNKGUI_WITH_BGFX=OFF itself (the `nojuce` preset does).
# Emscripten has no bgfx here: FunkGui::web is its GPU layer, and FUNKGUI_WITH_BGFX is turned off there as before.
#
# FUNKGUI_WITH_DESKTOP (v0.28.0; OFF): FunkGui::desktop, the host of a Panel in a window of SDL3's with no JUCE
# (include/funkgui/desktop/DesktopHost.h). It needs bgfx and excludes JUCE in this release: the desktop host and
# JUCE's render views both define the three functions of gpu/NativeSurface.h that BgfxContext calls.
if(NOT FUNKGUI_WITH_JUCE AND NOT FUNKGUI_HARNESS_ONLY)
  if(FUNKGUI_WITH_PRESETS)
    message(STATUS "FunkGui: FUNKGUI_WITH_JUCE=OFF: FunkGui::presets needs JUCE and is not defined")
  endif()
  set(FUNKGUI_WITH_PRESETS OFF)
  if(EMSCRIPTEN AND FUNKGUI_WITH_BGFX)
    message(STATUS "FunkGui: Emscripten: FunkGui::gpu (bgfx) is not defined; FunkGui::web is the GPU layer")
    set(FUNKGUI_WITH_BGFX OFF)
  endif()
endif()
if(FUNKGUI_WITH_DESKTOP AND NOT FUNKGUI_HARNESS_ONLY)
  if(FUNKGUI_WITH_JUCE)
    message(FATAL_ERROR "FunkGui: FUNKGUI_WITH_DESKTOP needs FUNKGUI_WITH_JUCE=OFF in this release (the desktop host "
                        "and JUCE's render views both define gpu/NativeSurface.h's functions)")
  endif()
  if(NOT FUNKGUI_WITH_BGFX)
    message(FATAL_ERROR "FunkGui: FUNKGUI_WITH_DESKTOP needs FUNKGUI_WITH_BGFX=ON (FunkGui::desktop draws through "
                        "FunkGui::gpu)")
  endif()
elseif(FUNKGUI_WITH_DESKTOP)
  set(FUNKGUI_WITH_DESKTOP OFF)                      # harness only: nothing else is defined
endif()
# FUNKGUI_BUILD_EXAMPLES (v0.29.0): examples/, small desktop applications over FunkGui::desktop (examples/README.md).
# ON by default at top level where FunkGui::desktop is built (the `desktop` preset); a consumer never builds them.
# A JUCE build with the GPU layer (`agent-gui`) builds one example when it is turned ON by hand, juce_plugin (a
# plug-in whose editor is a ui::View): OFF by default there, because the plug-in compiles JUCE's modules itself.
if(PROJECT_IS_TOP_LEVEL AND FUNKGUI_WITH_DESKTOP)
  set(_fg_examples_default ON)
else()
  set(_fg_examples_default OFF)
endif()
option(FUNKGUI_BUILD_EXAMPLES "examples/ (FUNKGUI_WITH_DESKTOP; or JUCE with bgfx: the plug-in example)" ${_fg_examples_default})
if(EMSCRIPTEN AND FUNKGUI_WITH_JUCE AND NOT FUNKGUI_HARNESS_ONLY)
  message(FATAL_ERROR "FunkGui: JUCE does not build with Emscripten: set FUNKGUI_WITH_JUCE=OFF (the JUCE-free "
                      "FunkGui::core) or FUNKGUI_HARNESS_ONLY=ON")
endif()
if(PROJECT_IS_TOP_LEVEL AND FUNKGUI_WITH_JUCE)
  funkgui_juce_compile_workarounds()                 # before any target: JUCE's modules compile inside FunkGui's
endif()
if(FUNKGUI_BUILD_TESTS AND NOT FUNKGUI_HARNESS_ONLY AND NOT FUNKGUI_BUILD_TOOLS)
  message(FATAL_ERROR "FunkGui: FUNKGUI_BUILD_TESTS needs FUNKGUI_BUILD_TOOLS (fg.font.probe and fg.prefs.check run "
                      "tools)")
endif()

include(${PROJECT_SOURCE_DIR}/cmake/FunkGuiDeps.cmake)
include(${PROJECT_SOURCE_DIR}/cmake/FunkGuiTargets.cmake)

if(FUNKGUI_BUILD_TESTS)
  enable_testing()
  add_subdirectory(test)
endif()

# The examples (v0.29.0) after the tests, whose funkgui_tests they join (examples/CMakeLists.txt).
if(FUNKGUI_BUILD_EXAMPLES)
  if(TARGET FunkGuiDesktop OR (FUNKGUI_WITH_JUCE AND TARGET FunkGuiGpu))
    add_subdirectory(examples)
  else()
    message(STATUS "FunkGui: FUNKGUI_BUILD_EXAMPLES needs FunkGui::desktop (FUNKGUI_WITH_DESKTOP), or JUCE with "
                   "FunkGui::gpu for the plug-in example; no examples")
  endif()
endif()

set(_fg_summary "FunkGui::harness")
foreach(_t core gpu presets web desktop)
  if(TARGET FunkGui::${_t})
    string(APPEND _fg_summary ", FunkGui::${_t}")
  endif()
endforeach()
if(NOT FUNKGUI_WITH_JUCE AND NOT FUNKGUI_HARNESS_ONLY)
  string(APPEND _fg_summary " (without JUCE)")
endif()
if(TARGET FunkPresets)
  get_target_property(_fg_presets_sources FunkPresets INTERFACE_SOURCES)
  if(NOT _fg_presets_sources)
    string(APPEND _fg_summary " (presets: empty placeholder)")
  endif()
endif()
if(FUNKGUI_WITH_BGFX AND NOT FUNKGUI_HARNESS_ONLY)
  if(FUNKGUI_SHADERC)
    string(APPEND _fg_summary "; shaderc: ${FUNKGUI_SHADERC}")
  else()
    string(APPEND _fg_summary "; shaderc: built from bgfx.cmake")
  endif()
endif()
message(STATUS "FunkGui ${FUNKGUI_VERSION}: ${_fg_summary}")
