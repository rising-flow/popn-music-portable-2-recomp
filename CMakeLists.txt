cmake_minimum_required(VERSION 3.16)
project(popn2_recomp VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(PSPRECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/refs/psprecomp" CACHE PATH "psprecomp source tree")
if(NOT EXISTS "${PSPRECOMP_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "psprecomp not found at ${PSPRECOMP_DIR}")
endif()

set(PSPRECOMP_REAL_THREADS ON CACHE BOOL "Real guest threads" FORCE)
set(PSPRECOMP_VULKAN ON CACHE BOOL "Vulkan renderer" FORCE)
set(PSPRECOMP_SDL2 ON CACHE BOOL "SDL2 window/audio/input backend" FORCE)
set(PSPRECOMP_BUILD_RECOMPILER OFF CACHE BOOL "Recompiler already built in tools/bin" FORCE)

add_subdirectory("${PSPRECOMP_DIR}" psprecomp)
add_subdirectory(game)
