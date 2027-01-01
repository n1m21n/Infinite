# The plate (cymbal and gong) kernel's checks and timing, without the app.
cmake_minimum_required(VERSION 3.16)
project(plate CXX)
set(CMAKE_CXX_STANDARD 17)
add_executable(plate plate.cpp)
target_include_directories(plate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
if(NOT MSVC)
  target_compile_options(plate PRIVATE -Wall -Werror)
endif()
