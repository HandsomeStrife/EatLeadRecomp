# eatlead - ReXGlue Recompiled Project
#
# The SDK package provides rexglue_project and the rexglue_setup_* functions.

cmake_minimum_required(VERSION 3.25)
project(eatlead LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Every binary is checked for one toml++ mode once linked (Linux; notes/bugs.md, I1).
include(cmake/EatleadTomlCheck.cmake)

if (REXSDK_DIR)
  add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
else ()
  # The SDK is the installed prefix of the pinned submodule (scripts/build-sdk.sh or .ps1), or an
  # explicit EATLEAD_REXGLUE_PREFIX. Never the CMake user package registry, which would pick
  # whichever registered SDK of the same version it finds first, nor a remembered rexglue_DIR.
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
  option(EATLEAD_ALLOW_UNPATCHED_SDK
         "Accept an SDK without our patches, such as a plain release (labels flicker again)" OFF)
  if (NOT EXISTS "${EATLEAD_REXGLUE_PREFIX}")
    message(FATAL_ERROR
            "No ReXGlue SDK at ${EATLEAD_REXGLUE_PREFIX}. Build the pinned submodule with "
            "scripts/build-sdk.sh (Linux) or scripts/build-sdk.ps1 (Windows), or pass "
            "-DEATLEAD_REXGLUE_PREFIX=<installed SDK prefix>.")
  endif ()
  file(REAL_PATH "${EATLEAD_REXGLUE_PREFIX}" _eatlead_sdk_prefix)

  # A deliberate change of EATLEAD_REXGLUE_PREFIX drops the SDK found for the previous one.
  if (DEFINED CACHE{_EATLEAD_REXGLUE_PREFIX_USED} AND
      NOT _EATLEAD_REXGLUE_PREFIX_USED STREQUAL _eatlead_sdk_prefix)
    unset(rexglue_DIR CACHE)
  endif ()
  # Any other remembered SDK is refused. A build folder configured before the submodule, or with
  # -Drexglue_DIR, still points at an SDK such as the plain v0.13.1 release: it builds and runs,
  # but RTV without the decal depth-bias fix brings the label flicker back, with no error at all.
  if (rexglue_DIR AND NOT rexglue_DIR MATCHES "-NOTFOUND$")
    set(_eatlead_cached_sdk "${rexglue_DIR}")
    if (EXISTS "${rexglue_DIR}")
      file(REAL_PATH "${rexglue_DIR}" _eatlead_cached_sdk)
    endif ()
    cmake_path(IS_PREFIX _eatlead_sdk_prefix "${_eatlead_cached_sdk}" NORMALIZE _eatlead_inside)
    if (NOT _eatlead_inside)
      message(FATAL_ERROR
              "This build folder is set to the ReXGlue SDK at\n  ${rexglue_DIR}\n"
              "but this port uses the SDK at\n  ${EATLEAD_REXGLUE_PREFIX}\n"
              "The remembered one is most likely the plain v0.13.1 release from before the SDK "
              "became a submodule. It would build, but without our SDK patches the label flicker "
              "comes back. Forget it with\n  cmake -U rexglue_DIR <your usual arguments>\n"
              "or delete CMakeCache.txt. To use a different SDK on purpose, pass "
              "-DEATLEAD_REXGLUE_PREFIX=<its install prefix> instead of rexglue_DIR.")
    endif ()
  endif ()
  # No version here: the check below explains a wrong version better than find_package does.
  find_package(rexglue REQUIRED CONFIG PATHS "${EATLEAD_REXGLUE_PREFIX}" NO_DEFAULT_PATH)
  set(_EATLEAD_REXGLUE_PREFIX_USED "${_eatlead_sdk_prefix}" CACHE INTERNAL "")
  # Our fork's patches sit on top of the release tag, so a patched SDK reports <base>.N, with N
  # our patch count (cmake/EatleadSdkVersion.cmake).
  include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/EatleadSdkVersion.cmake")
  eatlead_check_sdk_version("${rexglue_VERSION}" "${EATLEAD_REXGLUE_PREFIX}" _eatlead_sdk_error)
  if (_eatlead_sdk_error AND NOT EATLEAD_ALLOW_UNPATCHED_SDK)
    message(FATAL_ERROR "${_eatlead_sdk_error}\n"
                        "To use this SDK anyway, pass -DEATLEAD_ALLOW_UNPATCHED_SDK=ON.")
  elseif (_eatlead_sdk_error)
    message(WARNING "EATLEAD_ALLOW_UNPATCHED_SDK is ON, so this SDK is used anyway.\n"
                    "${_eatlead_sdk_error}")
  endif ()
  message(STATUS "ReXGlue SDK: ${rexglue_DIR} (${rexglue_VERSION})")
endif ()
rexglue_project(eatlead OUTPUT_DIR generated/default)

# Host sources. src/main.cpp stays on the executable.
set(EATLEAD_HOST_SOURCES src/eatlead_hooks.cpp src/eatlead_quit.cpp src/eatlead_quit_data.cpp
                         src/eatlead_dialog_ops.cpp src/eatlead_settings_menu.cpp
                         src/eatlead_settings_menu_logic.cpp src/eatlead_settings_menu_rows.cpp
                         src/eatlead_report_box.cpp
                         src/eatlead_strings.cpp src/eatlead_skip_intro.cpp
                         src/eatlead_cutscenes.cpp src/eatlead_pad_inject.cpp
                         src/eatlead_game_state.cpp src/eatlead_load_waits.cpp src/eatlead_focus.cpp
                         src/eatlead_autoplay.cpp src/eatlead_autoplay_script.cpp
                         src/eatlead_frame_capture.cpp src/eatlead_pad.cpp src/eatlead_display_type.cpp
                         src/eatlead_glyph_sheet.cpp src/eatlead_glyphs.cpp src/eatlead_kbm.cpp
                         src/eatlead_resume.cpp src/eatlead_game_options.cpp
                         src/eatlead_cursor.cpp src/eatlead_fov.cpp src/eatlead_script_rate.cpp)

# OBJECT and never STATIC, an archive drops the REX_EXPORT symbols.
add_library(eatlead_common OBJECT ${EATLEAD_HOST_SOURCES})
# toml++ (header only) for the PC Settings menu's config writes.
target_include_directories(eatlead_common SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/thirdparty/tomlplusplus)
# toml++ is header only: every file that includes it must see the same configuration, or the linker
# mixes inline code built for different layouts (an exception-enabled settings menu next to the
# launcher's TOML_EXCEPTIONS 0 corrupted warm.toml writes and aborted the game, notes/bugs.md I1).
target_compile_definitions(eatlead_common PRIVATE TOML_EXCEPTIONS=0)
rexglue_setup_host_library(eatlead_common)
# The mouse pointer (src/eatlead_cursor.cpp) through the same shared SDL3 the SDK's UI driver uses.
target_link_libraries(eatlead_common PRIVATE SDL3::SDL3)

if (WIN32)
  add_executable(eatlead WIN32 src/main.cpp)
  # The app icon. An absolute path, so rc.exe and llvm-rc (which compiles a preprocessed copy in
  # the build folder) both find it; neither tracks it, hence OBJECT_DEPENDS.
  cmake_path(SET EATLEAD_ICON NORMALIZE "${CMAKE_CURRENT_SOURCE_DIR}/../release/icon/eatlead.ico")
  configure_file(src/eatlead.rc.in "${CMAKE_CURRENT_BINARY_DIR}/eatlead.rc" @ONLY)
  target_sources(eatlead PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/eatlead.rc")
  set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/eatlead.rc" PROPERTIES
                              OBJECT_DEPENDS "${EATLEAD_ICON}")
else ()
  add_executable(eatlead src/main.cpp)
endif ()

rexglue_setup_target(eatlead)
target_link_libraries(eatlead PRIVATE eatlead_common)

# Install wizard and updater (port/launcher).
add_subdirectory(launcher)
target_link_libraries(eatlead PRIVATE eatlead_launcher_ui)
