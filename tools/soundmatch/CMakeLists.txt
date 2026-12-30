# Sound to patch without the app: the matcher, the Field sample compiler and nothing else.
#   cmake -S tools/soundmatch -B build-sm -DCMAKE_BUILD_TYPE=Release && cmake --build build-sm
#   build-sm/soundmatch selftest
cmake_minimum_required(VERSION 3.20)
project(soundmatch CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SRC ${CMAKE_CURRENT_LIST_DIR}/../../src)
add_executable(soundmatch
    soundmatch.cpp
    ${SRC}/core/soundmatch/Analysis.cpp
    ${SRC}/core/soundmatch/Match.cpp
    ${SRC}/core/field/BackendRegister.cpp
    ${SRC}/core/field/FieldLex.cpp
    ${SRC}/core/field/FieldParse.cpp
    ${SRC}/core/bci/BciTypes.cpp
)
target_include_directories(soundmatch PRIVATE ${SRC} ${SRC}/core)
find_package(Threads REQUIRED)
target_link_libraries(soundmatch PRIVATE Threads::Threads)
if(MSVC)
    target_compile_definitions(soundmatch PRIVATE _USE_MATH_DEFINES NOMINMAX)
    target_compile_options(soundmatch PRIVATE /utf-8)
endif()
