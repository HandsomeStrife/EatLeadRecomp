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
  # The SDK is the installed prefix of the pinned submodule (scripts/build-sdk.sh or .ps1), or an
  # explicit EATLEAD_REXGLUE_PREFIX / rexglue_DIR. Never the CMake user package registry, which
  # would pick whichever registered SDK of the same version it finds first.
  set(CMAKE_FIND_USE_PACKAGE_REGISTRY OFF)
  if (CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm64|ARM64|aarch64)$")
    set(_eatlead_sdk_arch arm64)
  else ()
    set(_eatlead_sdk_arch amd64)
  endif ()
  if (WIN32)
    set(_eatlead_sdk_preset win-${_eatlead_sdk_arch})
  elseif (APPLE)
    set(_eatlead_sdk_preset mac-${_eatlead_sdk_arch})
  else ()
    set(_eatlead_sdk_preset linux-${_eatlead_sdk_arch})
  endif ()
  set(EATLEAD_REXGLUE_PREFIX
      "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/rexglue-sdk/out/install/${_eatlead_sdk_preset}"
      CACHE PATH "Installed ReXGlue SDK prefix")
  if (NOT rexglue_DIR AND NOT EXISTS "${EATLEAD_REXGLUE_PREFIX}")
    message(FATAL_ERROR
            "No ReXGlue SDK at ${EATLEAD_REXGLUE_PREFIX}. Build the pinned submodule with "
            "scripts/build-sdk.sh (Linux) or scripts/build-sdk.ps1 (Windows), or pass "
            "-DEATLEAD_REXGLUE_PREFIX=<installed SDK prefix>.")
  endif ()
  find_package(rexglue 0.13.1 REQUIRED CONFIG PATHS "${EATLEAD_REXGLUE_PREFIX}" NO_DEFAULT_PATH)
  message(STATUS "ReXGlue SDK: ${rexglue_DIR}")
endif ()
rexglue_project(eatlead OUTPUT_DIR generated/default)

# Host sources. src/main.cpp stays on the executable.
set(EATLEAD_HOST_SOURCES src/eatlead_hooks.cpp src/eatlead_quit.cpp)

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
