# eatlead - ReXGlue Recompiled Project
#
# The SDK package provides rexglue_project and the rexglue_setup_* functions.

cmake_minimum_required(VERSION 3.25)
project(eatlead LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (REXSDK_DIR)
  add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
else ()
  find_package(rexglue 0.13.1 REQUIRED CONFIG)
endif ()
rexglue_project(eatlead OUTPUT_DIR generated/default)

# Host sources. src/main.cpp stays on the executable.
set(EATLEAD_HOST_SOURCES src/eatlead_hooks.cpp src/eatlead_quit.cpp src/eatlead_skip_intro.cpp
                         src/eatlead_cutscenes.cpp src/eatlead_pad_inject.cpp
                         src/eatlead_game_state.cpp src/eatlead_load_waits.cpp src/eatlead_focus.cpp)

# OBJECT and never STATIC, an archive drops the REX_EXPORT symbols.
add_library(eatlead_common OBJECT ${EATLEAD_HOST_SOURCES})
rexglue_setup_host_library(eatlead_common)

if (WIN32)
  add_executable(eatlead WIN32 src/main.cpp)
else ()
  add_executable(eatlead src/main.cpp)
endif ()

rexglue_setup_target(eatlead)
target_link_libraries(eatlead PRIVATE eatlead_common)
