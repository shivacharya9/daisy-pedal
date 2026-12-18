# Desktop build: effects + DaisySP compiled for your computer, plus the
# fxrender / fxgen tools and the fxtests test suite. No libDaisy needed.
#
#   cmake -S . -B build && cmake --build build -j && ./build/fxtests
cmake_minimum_required(VERSION 3.16)
project(daisy_pedal_host CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# DaisySP: hardware-independent DSP library (MIT licensed core).
add_subdirectory(lib/DaisySP EXCLUDE_FROM_ALL)
target_compile_options(DaisySP PRIVATE -w)
# Treat DaisySP headers as system headers so its warnings do not drown ours.
get_target_property(DSP_INC DaisySP INTERFACE_INCLUDE_DIRECTORIES)
set_target_properties(DaisySP PROPERTIES INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${DSP_INC}")

# Every folder in effects/ with an effect.h is an effect, and so is every
# dev/<project>/<name>/ folder (experiments kept buildable for comparison,
# e.g. dev/octave/). Folders starting with "_" are ignored. The registry is
# generated so adding an effect never needs a CMake edit. Effect folder
# names must be unique across effects/ and dev/.
file(GLOB EFFECT_HEADERS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/effects/*/effect.h
     ${CMAKE_SOURCE_DIR}/dev/*/*/effect.h)
file(GLOB EFFECT_TESTS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/effects/*/test.cpp
     ${CMAKE_SOURCE_DIR}/dev/*/*/test.cpp)
set(REG_INCLUDES "")
set(REG_ENTRIES "")
foreach(hdr ${EFFECT_HEADERS})
  get_filename_component(dir ${hdr} DIRECTORY)
  get_filename_component(name ${dir} NAME)
  if(name MATCHES "^_")
    continue()
  endif()
  file(RELATIVE_PATH rel ${CMAKE_SOURCE_DIR} ${hdr})
  string(APPEND REG_INCLUDES "#include \"${rel}\"\n")
  string(APPEND REG_ENTRIES "      {\"${name}\", [] { return std::unique_ptr<fx::EffectBase>(new fx::${name}::Effect()); }},\n")
endforeach()
configure_file(host/registry.cpp.in ${CMAKE_BINARY_DIR}/generated/registry.cpp @ONLY)

add_library(fxhost STATIC host/wav.cpp ${CMAKE_BINARY_DIR}/generated/registry.cpp)
target_include_directories(fxhost PUBLIC core host ${CMAKE_SOURCE_DIR})
target_link_libraries(fxhost PUBLIC DaisySP)
target_compile_options(fxhost PUBLIC -Wall -Wextra -Wno-unused-parameter)

add_executable(fxrender host/render.cpp)
target_link_libraries(fxrender fxhost)

add_executable(fxgen host/gen.cpp)
target_link_libraries(fxgen fxhost)

add_executable(fxtests tests/main.cpp tests/generic_tests.cpp ${EFFECT_TESTS})
target_include_directories(fxtests PRIVATE tests)
target_link_libraries(fxtests fxhost)

enable_testing()
add_test(NAME fxtests COMMAND fxtests)
