# PFFFT's single-precision transforms as one static library, without the
# library's double precision, fast convolution, DSP helpers, tests or
# benchmarks, and without flags for the building machine's processor: SSE on
# x86-64 and NEON on ARM64 are always there.
cmake_minimum_required(VERSION 3.16)
project(pffft C)

set(PFFFT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
add_library(pffft "${PFFFT_ROOT}/src/pffft.c" "${PFFFT_ROOT}/src/pffft_common.c")
target_include_directories(pffft
  PUBLIC
    $<BUILD_INTERFACE:${PFFFT_ROOT}/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    "${PFFFT_ROOT}/src"
    "${PFFFT_ROOT}/include/pffft")
# Four-element scalar vectors where a processor has no SIMD the library knows.
target_compile_definitions(pffft PRIVATE _USE_MATH_DEFINES PFFFT_SCALVEC_ENABLED=1
  PUBLIC PFFFT_STATIC_DEFINE)
if(NOT MSVC)
  target_link_libraries(pffft PUBLIC m)
endif()

install(TARGETS pffft EXPORT pffft-config)
install(EXPORT pffft-config NAMESPACE pffft:: DESTINATION share/pffft)
if(NOT DISABLE_INSTALL_HEADERS)
  install(FILES "${PFFFT_ROOT}/include/pffft/pffft.h" DESTINATION include/pffft)
endif()
