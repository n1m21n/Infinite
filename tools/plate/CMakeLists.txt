# The plate (cymbal and gong) kernel's checks and timing, without the app.
cmake_minimum_required(VERSION 3.16)
project(plate CXX)
set(CMAKE_CXX_STANDARD 17)
add_executable(plate plate.cpp)
target_include_directories(plate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
if(NOT MSVC)
  target_compile_options(plate PRIVATE -Wall -Werror)
endif()
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  # A false report on the flat plate's half-grid buffers, which appears or not with how it is inlined.
  target_compile_options(plate PRIVATE -Wno-maybe-uninitialized)
endif()
