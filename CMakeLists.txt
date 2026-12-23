cmake_minimum_required(VERSION 3.28)

project(ghostnote
  VERSION 0.1.0
  DESCRIPTION "Free and open-source tablature editor, score editor and music studio"
  # JUCE refuses to configure unless the top-level project enables C.
  LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# No C++20/23 modules (ADR-0001): skip dependency scanning.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

option(GHOSTNOTE_BUILD_APP "Build the Qt desktop application" ON)
option(GHOSTNOTE_BUILD_TESTS "Build unit and integration tests" ON)
option(GHOSTNOTE_BUILD_FUZZERS "Build coverage-guided libFuzzer targets" OFF)
option(GHOSTNOTE_WARNINGS_AS_ERRORS "Treat compiler warnings in Ghostnote sources as errors" OFF)
# Sanitizers built into Ghostnote's own code, such as "address,undefined" (the
# sanitize preset, ADR-0105); see cmake/GhostnoteWarnings.cmake.
set(GHOSTNOTE_SANITIZE "" CACHE STRING "Sanitizers for Ghostnote's own code with GCC or Clang")
if(GHOSTNOTE_SANITIZE AND MSVC)
  message(FATAL_ERROR "GHOSTNOTE_SANITIZE needs GCC or Clang (Linux or macOS)")
endif()
if(GHOSTNOTE_SANITIZE MATCHES "(^|,)realtime(,|$)")
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "RealtimeSanitizer (GHOSTNOTE_SANITIZE=realtime) needs Clang 20 or later")
  endif()
  if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 20)
    message(FATAL_ERROR "RealtimeSanitizer (GHOSTNOTE_SANITIZE=realtime) needs Clang 20 or later (found ${CMAKE_CXX_COMPILER_VERSION})")
  endif()
endif()
if(GHOSTNOTE_BUILD_FUZZERS AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "GHOSTNOTE_BUILD_FUZZERS needs Clang (with libFuzzer)")
endif()

# A compiler cache such as ccache (CI sets one) can only reuse MSVC objects that
# carry their debug information (/Z7), not the ones that share a .pdb (/Zi).
if(MSVC AND (CMAKE_CXX_COMPILER_LAUNCHER OR DEFINED ENV{CMAKE_CXX_COMPILER_LAUNCHER}))
  set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
endif()

# Every executable (app, CLI, tests) lands in build/<preset>/bin.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")

# The optimised build with debug information (the release preset, which the
# packages and the benchmarks use) as MSVC's own release build (ADR-0144):
# CMake's flags for it inline only functions marked inline (/Ob1), and its
# /DEBUG link is incremental, which pads every function and keeps unreferenced
# and identical code (/DEBUG turns /OPT:REF and /OPT:ICF off). The debug
# information still goes to the .pdb beside each program.
if(MSVC)
  foreach(lang C CXX)
    string(REPLACE "/Ob1" "/Ob2" CMAKE_${lang}_FLAGS_RELWITHDEBINFO
      "${CMAKE_${lang}_FLAGS_RELWITHDEBINFO}")
  endforeach()
  foreach(kind EXE SHARED MODULE)
    string(REPLACE "/INCREMENTAL" "" _ghostnote_link_flags
      "${CMAKE_${kind}_LINKER_FLAGS_RELWITHDEBINFO}")
    set(CMAKE_${kind}_LINKER_FLAGS_RELWITHDEBINFO
      "${_ghostnote_link_flags} /INCREMENTAL:NO /OPT:REF /OPT:ICF")
    if(CMAKE_LINKER MATCHES "[Ll][Ll][Dd]-[Ll][Ii][Nn][Kk]")
      string(REPLACE "/INCREMENTAL" "" _ghostnote_debug_link_flags
        "${CMAKE_${kind}_LINKER_FLAGS_DEBUG}")
      set(CMAKE_${kind}_LINKER_FLAGS_DEBUG "${_ghostnote_debug_link_flags} /INCREMENTAL:NO")
    endif()
  endforeach()
  if(CMAKE_LINKER MATCHES "[Ll][Ll][Dd]-[Ll][Ii][Nn][Kk]")
    foreach(lang C CXX)
      set(CMAKE_${lang}_LINK_LIBRARY_USING_WHOLE_ARCHIVE "LINKER:/WHOLEARCHIVE:<LIBRARY>")
      set(CMAKE_${lang}_LINK_LIBRARY_USING_WHOLE_ARCHIVE_SUPPORTED TRUE)
      set(CMAKE_${lang}_LINK_LIBRARY_WHOLE_ARCHIVE_ATTRIBUTES LIBRARY_TYPE=STATIC DEDUPLICATION=YES OVERRIDE=DEFAULT)
    endforeach()
  endif()
endif()

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")
include(GNUInstallDirs)
include(GhostnoteWarnings)
include(GhostnoteDependencies)

# Optimisation across translation units at link time, for optimised builds
# only. Off: with MSVC it made the binaries a quarter smaller but no faster,
# and imports and PDF writing slower (docs/performance.md). On for measuring
# other toolchains: cmake --preset release -DGHOSTNOTE_IPO=ON.
option(GHOSTNOTE_IPO "Optimise across translation units at link time in optimised builds" OFF)
if(GHOSTNOTE_IPO)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT ghostnote_ipo_supported OUTPUT ghostnote_ipo_output LANGUAGES CXX)
  if(ghostnote_ipo_supported)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
  else()
    message(WARNING "GHOSTNOTE_IPO is on, but this toolchain cannot do it: ${ghostnote_ipo_output}")
  endif()
endif()

# Where ghostnote-cli and its fonts install (ADR-0048): inside the app bundle on
# macOS, so the disk image holds one thing to drag; next to the app elsewhere.
if(APPLE AND GHOSTNOTE_BUILD_APP)
  set(GHOSTNOTE_INSTALL_TOOLS_DIR "ghostnote.app/Contents/MacOS")
else()
  set(GHOSTNOTE_INSTALL_TOOLS_DIR "${CMAKE_INSTALL_BINDIR}")
endif()

add_compile_options("$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")

add_subdirectory(src/core)
add_subdirectory(src/files)
add_subdirectory(src/io)
add_subdirectory(src/notation)
add_subdirectory(src/audio)
add_subdirectory(src/update)
add_subdirectory(src/steps)
add_subdirectory(src/chat)
add_subdirectory(src/cli)
if(GHOSTNOTE_BUILD_APP)
  add_subdirectory(src/app)
endif()

if(GHOSTNOTE_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
elseif(GHOSTNOTE_BUILD_FUZZERS)
  add_subdirectory(tests/fuzz)
endif()

include(GhostnotePackaging)
