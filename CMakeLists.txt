cmake_minimum_required(VERSION 3.24)
project(MotionForge VERSION 0.8.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

if(MSVC)
    # RelWithDebInfo defaults to /Ob1 (almost no inlining), which makes the
    # per-pixel effect code several times slower. Use full inlining (as in
    # Release) while keeping debug symbols.
    string(REPLACE "/Ob1" "/Ob2" CMAKE_CXX_FLAGS_RELWITHDEBINFO "${CMAKE_CXX_FLAGS_RELWITHDEBINFO}")
    add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus /MP)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
endif()

option(MF_BUILD_TESTS "Build the test suite" ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Sql Svg Concurrent OpenGL Test)
include(cmake/FFmpeg.cmake)

add_compile_definitions(MF_VERSION="${PROJECT_VERSION}")

add_subdirectory(third_party/miniaudio)
add_subdirectory(src)

if(MF_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
