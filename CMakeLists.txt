cmake_minimum_required(VERSION 3.20)

project(Alethia VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(ALETHIA_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(ALETHIA_BUILD_TESTS "Build Alethia unit and integration tests" ON)

add_library(alethia_compile_options INTERFACE)
target_compile_features(alethia_compile_options INTERFACE cxx_std_20)
if(MSVC)
    target_compile_options(alethia_compile_options INTERFACE /W4 $<$<BOOL:${ALETHIA_WARNINGS_AS_ERRORS}>:/WX>)
else()
    target_compile_options(alethia_compile_options INTERFACE -Wall -Wextra -Wpedantic $<$<BOOL:${ALETHIA_WARNINGS_AS_ERRORS}>:-Werror>)
endif()

add_subdirectory(libs/core)
add_subdirectory(libs/services)
add_subdirectory(libs/adapters)
add_subdirectory(apps/alethia)

if(ALETHIA_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
