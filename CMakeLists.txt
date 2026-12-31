cmake_minimum_required(VERSION 3.24)

project(TsukihimeEngine
    VERSION 0.1.0
    DESCRIPTION "Personal C++ Graphics & Game Engine"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(TSUKIHIME_BUILD_TESTS "Build Ciel unit tests" ON)


add_library(tsukihime_compiler_options INTERFACE)
if(MSVC)
    target_compile_options(tsukihime_compiler_options INTERFACE
        /W4
        /permissive-
	/utf8
        /arch:AVX2
        $<$<CONFIG:Release>:/O2>
    )
    target_compile_definitions(tsukihime_compiler_options INTERFACE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
else()
    target_compile_options(tsukihime_compiler_options INTERFACE
        -Wall -Wextra -Wpedantic
        -mavx2
        $<$<CONFIG:Release>:-O3>
    )
endif()

include(cmake/Dependencies.cmake)

add_subdirectory(src/Arcueid)
add_subdirectory(src/Shiki)

if(TSUKIHIME_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests/Ciel)
endif()