# examples/StagePackage.cmake: stages the examples' package (examples/Package.cmake says what it holds). Run by the
# funkgui_examples_package target as `cmake -DFG_MANIFEST=<package-manifest-<config>.cmake> -P StagePackage.cmake`; the
# manifest (generated at configure time) names the executables, their sources, the licences and the folder. Only CMake's
# own commands: the same on macOS, Windows and Linux, with no shell's tools.

cmake_minimum_required(VERSION 3.21)   # its policies: an empty list element (no DLL) is kept (CMP0007)

if(NOT FG_MANIFEST OR NOT EXISTS "${FG_MANIFEST}")
  message(FATAL_ERROR "StagePackage.cmake: -DFG_MANIFEST=<manifest> is required (examples/Package.cmake writes it)")
endif()
include("${FG_MANIFEST}")
if(NOT FG_EXAMPLES)
  message(FATAL_ERROR "StagePackage.cmake: the manifest names no example")
endif()

# A fresh folder each time: nothing left over from an example that is gone.
file(REMOVE_RECURSE "${FG_OUT}")
file(MAKE_DIRECTORY "${FG_OUT}/licences")

# "text" re-flowed at `width` columns, each line after `indent`.
function(_fg_wrap text indent width out)
  # ; [ and ] would be read as a list's syntax: stand-ins while the words are a list
  string(REPLACE ";" "@FG_SEMI@" text "${text}")
  string(REPLACE "[" "@FG_LB@" text "${text}")
  string(REPLACE "]" "@FG_RB@" text "${text}")
  string(REGEX REPLACE "[ \t\r\n]+" ";" _words "${text}")
  set(_result "")
  set(_line "")
  foreach(_w IN LISTS _words)
    if(_w STREQUAL "")
      continue()
    endif()
    set(_measured "${indent}${_line} ${_w}")
    string(REGEX REPLACE "@FG_(SEMI|LB|RB)@" "x" _measured "${_measured}")
    string(LENGTH "${_measured}" _len)
    if(_line STREQUAL "")
      set(_line "${_w}")
    elseif(_len GREATER width)
      string(APPEND _result "${indent}${_line}\n")
      set(_line "${_w}")
    else()
      string(APPEND _line " ${_w}")
    endif()
  endforeach()
  if(NOT _line STREQUAL "")
    string(APPEND _result "${indent}${_line}\n")
  endif()
  string(REPLACE "@FG_SEMI@" ";" _result "${_result}")
  string(REPLACE "@FG_LB@" "[" _result "${_result}")
  string(REPLACE "@FG_RB@" "]" _result "${_result}")
  set(${out} "${_result}" PARENT_SCOPE)
endfunction()

# The first comment paragraph of an example's source, without its leading "<name>: ".
function(_fg_summary source name out)
  set(_text "")
  if(EXISTS "${source}")
    file(READ "${source}" _code)
    string(REPLACE ";" "@FG_SEMI@" _code "${_code}")
    string(REPLACE "[" "@FG_LB@" _code "${_code}")
    string(REPLACE "]" "@FG_RB@" _code "${_code}")
    string(REPLACE "\r" "" _code "${_code}")
    string(REPLACE "\n" ";" _lines "${_code}")
    foreach(_l IN LISTS _lines)
      if(NOT _l MATCHES "^//")
        break()
      endif()
      string(REGEX REPLACE "^//[ ]?" "" _l "${_l}")
      if(_l STREQUAL "")
        break()
      endif()
      string(APPEND _text " ${_l}")
    endforeach()
  endif()
  string(REPLACE "@FG_SEMI@" ";" _text "${_text}")
  string(REPLACE "@FG_LB@" "[" _text "${_text}")
  string(REPLACE "@FG_RB@" "]" _text "${_text}")
  string(STRIP "${_text}" _text)
  string(REGEX REPLACE "^${name}: *" "" _text "${_text}")
  if(_text STREQUAL "")
    set(_text "(see examples/README.md in FunkGui's repository)")
  else()
    string(SUBSTRING "${_text}" 0 1 _head)
    string(SUBSTRING "${_text}" 1 -1 _tail)
    string(TOUPPER "${_head}" _head)
    set(_text "${_head}${_tail}")
  endif()
  set(${out} "${_text}" PARENT_SCOPE)
endfunction()

# ---- The executables, their DLLs and their assets ------------------------------------------------------------------
set(_names "")
set(_summaries "")
set(_ships_inter OFF)
foreach(_row IN LISTS FG_EXAMPLES)
  string(REPLACE "|" ";" _row "${_row}")
  list(GET _row 0 _name)
  list(GET _row 1 _exe)
  list(GET _row 2 _dlls)
  list(GET _row 3 _source)
  if(NOT EXISTS "${_exe}")
    message(FATAL_ERROR "StagePackage.cmake: ${_name}: ${_exe} is not built")
  endif()
  file(COPY "${_exe}" DESTINATION "${FG_OUT}")               # keeps the executable bit
  get_filename_component(_exe_name "${_exe}" NAME)
  if(FG_STRIP)
    execute_process(COMMAND "${FG_STRIP}" "${FG_OUT}/${_exe_name}" RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
      message(FATAL_ERROR "StagePackage.cmake: ${FG_STRIP} ${_exe_name} failed (${_rc})")
    endif()
  endif()
  if(NOT _dlls STREQUAL "")
    string(REPLACE "*" ";" _dlls "${_dlls}")
    file(COPY ${_dlls} DESTINATION "${FG_OUT}")
  endif()
  get_filename_component(_exe_dir "${_exe}" DIRECTORY)
  if(IS_DIRECTORY "${_exe_dir}/assets/${_name}")
    file(MAKE_DIRECTORY "${FG_OUT}/assets")
    file(COPY "${_exe_dir}/assets/${_name}" DESTINATION "${FG_OUT}/assets")
  endif()
  if(EXISTS "${_source}")
    file(READ "${_source}" _code)
    if(_code MATCHES "Inter-Regular|fonts/Inter")
      set(_ships_inter ON)
    endif()
  endif()
  _fg_summary("${_source}" "${_name}" _summary)
  list(APPEND _names "${_name}")
  set("_summary_${_name}" "${_summary}")
endforeach()

# ---- Licences ------------------------------------------------------------------------------------------------------
file(GLOB_RECURSE _fonts LIST_DIRECTORIES false RELATIVE "${FG_OUT}" "${FG_OUT}/assets/*")
foreach(_f IN LISTS _fonts)
  string(TOLOWER "${_f}" _lower)
  if(NOT _lower MATCHES "\\.(ttf|otf|ttc|woff2?)$")
    continue()
  endif()
  get_filename_component(_base "${_lower}" NAME)
  if(_base MATCHES "^inter")
    set(_ships_inter ON)
  elseif(NOT _base MATCHES "^jetbrainsmono")
    message(WARNING "StagePackage.cmake: ${_f} is a font whose licence the package does not know: add it to "
                    "examples/Package.cmake's licences")
  endif()
endforeach()
if(_ships_inter)
  list(APPEND FG_LICENCES "${FG_INTER_LICENCE}|Inter-LICENSE.txt")
endif()
foreach(_pair IN LISTS FG_LICENCES)
  string(REPLACE "|" ";" _pair "${_pair}")
  list(GET _pair 0 _from)
  list(GET _pair 1 _to)
  if(NOT EXISTS "${_from}")
    message(FATAL_ERROR "StagePackage.cmake: missing licence ${_from}")
  endif()
  configure_file("${_from}" "${FG_OUT}/licences/${_to}" COPYONLY)
endforeach()

# ---- README.txt ----------------------------------------------------------------------------------------------------
set(_commit "")
if(DEFINED ENV{GITHUB_SHA} AND NOT "$ENV{GITHUB_SHA}" STREQUAL "")
  set(_commit "$ENV{GITHUB_SHA}")
  if(DEFINED ENV{GITHUB_REPOSITORY})
    set(_commit "$ENV{GITHUB_REPOSITORY} at ${_commit}")
  endif()
  if(DEFINED ENV{GITHUB_REF_NAME})
    string(APPEND _commit " ($ENV{GITHUB_REF_NAME})")
  endif()
elseif(FG_GIT)
  execute_process(COMMAND "${FG_GIT}" -C "${FG_SOURCE_DIR}" rev-parse HEAD OUTPUT_VARIABLE _commit
                  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  execute_process(COMMAND "${FG_GIT}" -C "${FG_SOURCE_DIR}" status --porcelain --untracked-files=no
                  OUTPUT_VARIABLE _dirty ERROR_QUIET)
  if(NOT _dirty STREQUAL "")
    string(APPEND _commit " with local changes")
  endif()
endif()
if(_commit STREQUAL "")
  set(_commit "an unknown commit")
endif()

list(GET _names 0 _first)
set(_run_first "funkgui_example_${_first}${FG_EXE_SUFFIX}")
if(FG_PLATFORM MATCHES "^windows")
  set(_how
"Run, from a Command Prompt or PowerShell in this folder (Windows 10 or later, a Direct3D 11 GPU, and the Microsoft
Visual C++ Redistributable, which most machines already have):
    .\\${_run_first}
    .\\${_run_first} --theme 1
or double-click an executable.")
elseif(FG_PLATFORM MATCHES "^macos")
  set(_how
"Run, from Terminal in this folder (the first line lets downloaded programs run; macOS 11 or later, Metal):
    xattr -dr com.apple.quarantine .
    ./${_run_first}
    ./${_run_first} --theme 1")
else()
  set(_how
"Run, from a terminal in this folder:
    ./${_run_first}
    ./${_run_first} --theme 1
What the executables need from the machine (Ubuntu's or Debian's package names in brackets):
- an X11 display, or XWayland under Wayland;
- a Vulkan driver: the loader libvulkan.so.1 (libvulkan1) and a GPU's driver, or Mesa's (mesa-vulkan-drivers, whose
  lavapipe draws without a GPU);
- the libraries they are linked with, beside glibc, libstdc++ and libgcc_s: libX11, libXext, libSM, libICE
  (libx11-6 libxext6 libsm6 libice6) and libglvnd's libOpenGL and libGLX (libopengl0 libglx0), which a desktop
  has.
SDL3 and bgfx are linked in. SDL opens libXcursor, libXi, libXrandr, libXfixes, libxkbcommon, libdbus and the sound
and input libraries when it finds them and does without those it does not.")
endif()

set(_readme
"FunkGui's examples (FunkGui ${FG_VERSION}): small, complete desktop applications made with FunkGui, one subject each,
in native windows over SDL3 and bgfx with no JUCE and no browser. Each executable is one example; the C++ of each is
examples/<name>/<name>.cpp in FunkGui's repository.

Built from ${_commit}, ${FG_PLATFORM}, ${FG_CONFIG}.

${_how}

Every example takes the same options:
    --theme 0|1      graphite or paper (default: the theme preference, which the examples' cells change)
    --hidden --frames <n> --shot <file.png>
                     run n frames in a hidden window, then write the last frame as the GPU drew it, and exit
    --help           the usage line
An example runs until its last window is closed. assets/ holds the files an example reads (keep it beside the
executables); licences/ holds the licences of FunkGui (GPL-3.0) and of the code and fonts in the executables.

The examples:
")
foreach(_name IN LISTS _names)
  _fg_wrap("${_summary_${_name}}" "    " 118 _para)
  string(APPEND _readme "\nfunkgui_example_${_name}${FG_EXE_SUFFIX}\n${_para}")
endforeach()
file(WRITE "${FG_OUT}/README.txt" "${_readme}")

# ---- What was staged -----------------------------------------------------------------------------------------------
file(GLOB_RECURSE _staged LIST_DIRECTORIES false "${FG_OUT}/*")
set(_total 0)
foreach(_f IN LISTS _staged)
  file(SIZE "${_f}" _size)
  math(EXPR _total "${_total} + ${_size}")
endforeach()
list(LENGTH _names _n)
list(LENGTH _staged _files)
math(EXPR _mib "${_total} / 1048576")
message(STATUS "funkgui-examples-${FG_PLATFORM}: ${_n} examples, ${_files} files, ${_mib} MiB in ${FG_OUT}")
