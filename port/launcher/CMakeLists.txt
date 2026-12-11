# eatlead launcher: install wizard, updater and their tools.
#
# Two ways in:
#   - From port/CMakeLists.txt (add_subdirectory), building eatlead_launcher_core and the UI
#     layer for the game.
#   - Standalone, for the SDK-free core, its tests and tools, with no XEX or SDK needed:
#       cmake -S port/launcher -B out/launcher -G Ninja -DCMAKE_CXX_COMPILER=clang++-20
#       cmake --build out/launcher && ctest --test-dir out/launcher

cmake_minimum_required(VERSION 3.25)
if (NOT DEFINED PROJECT_NAME)
  project(eatlead_launcher LANGUAGES C CXX)
  set(CMAKE_CXX_STANDARD 23)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(EATLEAD_LAUNCHER_STANDALONE ON)
  # The game's build includes this itself.
  include(${CMAKE_CURRENT_SOURCE_DIR}/../cmake/EatleadTomlCheck.cmake)
else ()
  enable_language(C)
endif ()

set(EATLEAD_THIRDPARTY "${CMAKE_CURRENT_SOURCE_DIR}/../thirdparty")
set(EATLEAD_DATA "${CMAKE_CURRENT_SOURCE_DIR}/../data")

# Monocypher (BSD-2/CC0), C.
add_library(eatlead_monocypher STATIC
  ${EATLEAD_THIRDPARTY}/monocypher/monocypher.c
  ${EATLEAD_THIRDPARTY}/monocypher/monocypher-ed25519.c)
target_include_directories(eatlead_monocypher PUBLIC ${EATLEAD_THIRDPARTY}/monocypher)
set_target_properties(eatlead_monocypher PROPERTIES POSITION_INDEPENDENT_CODE ON)

# miniz (MIT), C: reading update packages (tests also write them).
add_library(eatlead_miniz STATIC ${EATLEAD_THIRDPARTY}/miniz/miniz.c)
target_include_directories(eatlead_miniz SYSTEM PUBLIC ${EATLEAD_THIRDPARTY}/miniz)
set_target_properties(eatlead_miniz PROPERTIES POSITION_INDEPENDENT_CODE ON)

# The release signing public key (release/minisign.pub). Without it, update checks are refused.
set(EATLEAD_RELEASE_KEY "${CMAKE_CURRENT_SOURCE_DIR}/../../release/minisign.pub")
set(EATLEAD_RELEASE_KEY_INC "${CMAKE_CURRENT_BINARY_DIR}/generated/release_key.inc")
set(EATLEAD_RELEASE_KEY_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_bytes.cmake)
if (EXISTS ${EATLEAD_RELEASE_KEY})
  list(APPEND EATLEAD_RELEASE_KEY_DEPENDS ${EATLEAD_RELEASE_KEY})
else ()
  message(STATUS "No release/minisign.pub: this build can't check for updates")
endif ()
add_custom_command(
  OUTPUT ${EATLEAD_RELEASE_KEY_INC}
  COMMAND ${CMAKE_COMMAND} -DINPUT=${EATLEAD_RELEASE_KEY} -DOUTPUT=${EATLEAD_RELEASE_KEY_INC}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_bytes.cmake
  DEPENDS ${EATLEAD_RELEASE_KEY_DEPENDS}
  COMMENT "Embedding the release public key")

# The disc manifest, compiled in as bytes (hashes and names only, never game data).
set(EATLEAD_MANIFEST "${EATLEAD_DATA}/disc_445007EB.txt")
set(EATLEAD_MANIFEST_INC "${CMAKE_CURRENT_BINARY_DIR}/generated/disc_manifest_data.inc")
add_custom_command(
  OUTPUT ${EATLEAD_MANIFEST_INC}
  COMMAND ${CMAKE_COMMAND} -DINPUT=${EATLEAD_MANIFEST} -DOUTPUT=${EATLEAD_MANIFEST_INC}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_bytes.cmake
  DEPENDS ${EATLEAD_MANIFEST} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_bytes.cmake
  COMMENT "Embedding the disc manifest")

add_library(eatlead_launcher_core STATIC
  core/hash.cpp
  core/file_io.cpp
  core/disc_manifest.cpp
  core/builtin_manifest.cpp
  core/game_source.cpp
  core/probe.cpp
  core/install_job.cpp
  core/install_state.cpp
  core/iso_cleanup.cpp
  core/paths.cpp
  core/open_url.cpp
  core/preflight.cpp
  core/report.cpp
  core/game_finder.cpp
  core/pick_wait.cpp
  core/safe_path.cpp
  core/save_slots.cpp
  core/slot_picker.cpp
  core/shader_cache.cpp
  core/shader_prep_job.cpp
  core/shader_state.cpp
  core/uninstall.cpp
  core/optical_disc.cpp
  core/progress_estimate.cpp
  core/window_layout.cpp
  core/wizard_model.cpp
  core/precompile_model.cpp
  core/shader_lists.cpp
  core/title_icon.cpp
  core/shortcut_icon.cpp
  core/window_icon.cpp
  updater/semver.cpp
  updater/minisign.cpp
  updater/update_manifest.cpp
  updater/feed.cpp
  updater/updater.cpp
  ${EATLEAD_MANIFEST_INC}
  ${EATLEAD_RELEASE_KEY_INC})
target_include_directories(eatlead_launcher_core
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/core ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_include_directories(eatlead_launcher_core SYSTEM PRIVATE ${EATLEAD_THIRDPARTY}/xxhash
                           ${EATLEAD_THIRDPARTY}/tomlplusplus)
target_link_libraries(eatlead_launcher_core PRIVATE eatlead_monocypher eatlead_miniz)
# The same toml++ configuration in every file that includes it, here and in the port (port/CMakeLists.txt).
target_compile_definitions(eatlead_launcher_core PRIVATE TOML_EXCEPTIONS=0)
set_target_properties(eatlead_launcher_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (WIN32)
  target_link_libraries(eatlead_launcher_core PRIVATE winhttp shell32 ole32 advapi32 virtdisk user32)
  target_compile_definitions(eatlead_launcher_core PRIVATE _CRT_SECURE_NO_WARNINGS)
endif ()
find_package(Threads REQUIRED)
target_link_libraries(eatlead_launcher_core PUBLIC Threads::Threads)

# Version, injected by the release script (-DEATLEAD_VERSION=0.3.0).
if (NOT EATLEAD_VERSION)
  set(EATLEAD_VERSION "0.0.0-dev")
endif ()
# A version the updater can't read would turn off its downgrade protection: refuse it here.
if (NOT EATLEAD_VERSION MATCHES "^(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)(-[0-9A-Za-z-]+(\\.[0-9A-Za-z-]+)*)?$")
  message(FATAL_ERROR "EATLEAD_VERSION '${EATLEAD_VERSION}' is not a version like 0.1.0 or 0.1.0-playtest.1")
endif ()
target_compile_definitions(eatlead_launcher_core PUBLIC EATLEAD_VERSION="${EATLEAD_VERSION}")

# Command line tool: manifest, probe, extract, verify, update feed checks.
add_executable(eatlead-disc-tool cli/disc_tool.cpp)
target_link_libraries(eatlead-disc-tool PRIVATE eatlead_launcher_core eatlead_miniz)

if (EATLEAD_LAUNCHER_STANDALONE)
  enable_testing()
  add_executable(eatlead-launcher-tests
    tests/test_main.cpp
    tests/test_hash.cpp
    tests/test_xdvdfs.cpp
    tests/test_install.cpp
    tests/test_wizard.cpp
    tests/test_updater.cpp
    tests/test_playtest.cpp
    tests/test_review.cpp
    tests/test_uninstall.cpp
    tests/test_shaders.cpp
    tests/test_precompile.cpp
    tests/test_shader_lists.cpp
    tests/test_window.cpp
    tests/test_optical_disc.cpp
    tests/test_progress.cpp
    tests/test_save_slots.cpp
    tests/test_slot_picker.cpp
    tests/test_title_icon.cpp
    tests/test_recomp_launcher.cpp)
  target_include_directories(eatlead-launcher-tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests
                             ${EATLEAD_THIRDPARTY}/monocypher)
  # toml++ too: test_shaders.cpp reads prepared.toml the way the runtime does.
  target_include_directories(eatlead-launcher-tests SYSTEM PRIVATE ${EATLEAD_THIRDPARTY}/tomlplusplus)
  target_compile_definitions(eatlead-launcher-tests PRIVATE TOML_EXCEPTIONS=0)
  target_link_libraries(eatlead-launcher-tests PRIVATE eatlead_launcher_core eatlead_monocypher eatlead_miniz)
  target_compile_definitions(eatlead-launcher-tests PRIVATE
                             EATLEAD_TEST_VECTORS="${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors"
                             EATLEAD_RELEASE_KEY_FILE="${EATLEAD_RELEASE_KEY}")
  add_test(NAME launcher COMMAND eatlead-launcher-tests)
  # The disc icon's Windows code under Wine; skips itself without MinGW or Wine.
  if (NOT WIN32)
    add_test(NAME shortcut_icon_wine COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/shortcut_icon_wine_test.sh)
  endif ()
else ()
  # The UI layer needs the ReXGlue SDK; it is an OBJECT library like the port's host code.
  add_library(eatlead_launcher_ui OBJECT
    ui/launcher.cpp
    ui/launcher_settings.cpp
    ui/wizard_dialog.cpp
    ui/latched_dialog.cpp
    ui/update_dialog.cpp
    ui/update_flow.cpp
    ui/shader_prep_dialog.cpp
    ui/slot_picker_dialog.cpp
    ui/damage_notice_dialog.cpp
    ui/precompile_screen.cpp
    ui/launcher_window.cpp
    ui/disc_icon.cpp)
  target_include_directories(eatlead_launcher_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
  # The save picker's text comes from the port's string table (src/eatlead_strings), in the game's
  # five languages; the game's executable links both.
  target_include_directories(eatlead_launcher_ui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
  rexglue_setup_host_library(eatlead_launcher_ui)
  target_link_libraries(eatlead_launcher_ui PUBLIC eatlead_launcher_core)
  # The launcher's screens put the game's window in an ordinary window (ui/launcher_window.cpp),
  # through the same shared SDL3 the SDK's UI driver uses.
  target_link_libraries(eatlead_launcher_ui PRIVATE SDL3::SDL3)
  if (WIN32)
    # The wizard notices discs going in and out by subclassing the game's window.
    target_link_libraries(eatlead_launcher_ui PRIVATE comctl32)
  endif ()
endif ()
