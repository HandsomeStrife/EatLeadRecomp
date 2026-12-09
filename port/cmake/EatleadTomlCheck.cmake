# Checks the toml++ exception mode of every executable and shared library this build links
# (port/tests/toml_binary_check.sh; notes/bugs.md, I1). The targets are collected when configuring
# ends, from every directory, so new ones are checked without being listed here. One stamp per
# configuration depends on all of them: the check runs in every full build (and install), and again
# whenever one of them is relinked. Building a single target alone (--target eatlead) skips it.
# Linux only, as the check reads ELF symbol tables. On Windows the names live in the PDB, and the
# #error in eatlead_toml.h is the guard there.
include_guard(GLOBAL)

set(EATLEAD_TOML_CHECK_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/../tests/toml_binary_check.sh")
# Binaries known to use toml++: for these the check also fails if it finds no toml++ symbol at all.
set(EATLEAD_TOML_USERS eatlead eatlead-disc-tool eatlead-launcher-tests)

function(_eatlead_toml_binaries dir out)
  set(found)
  get_property(targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
  foreach (target IN LISTS targets)
    get_target_property(type ${target} TYPE)
    if (type MATCHES "^(EXECUTABLE|SHARED_LIBRARY|MODULE_LIBRARY)$")
      list(APPEND found ${target})
    endif ()
  endforeach ()
  get_property(subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
  foreach (subdir IN LISTS subdirs)
    # The port's own directories only: an SDK built in-tree (REXSDK_DIR) has its own toml++ with
    # exceptions, kept inside its libraries, which the check sees through what they export.
    cmake_path(IS_PREFIX CMAKE_SOURCE_DIR "${subdir}" NORMALIZE ours)
    if (NOT ours)
      continue()
    endif ()
    _eatlead_toml_binaries("${subdir}" more)
    list(APPEND found ${more})
  endforeach ()
  set(${out} ${found} PARENT_SCOPE)
endfunction()

function(_eatlead_toml_check)
  _eatlead_toml_binaries("${CMAKE_CURRENT_SOURCE_DIR}" targets)
  if (NOT targets)
    return()
  endif ()
  set(args)
  foreach (target IN LISTS targets)
    if (target IN_LIST EATLEAD_TOML_USERS)
      list(APPEND args --uses-toml)
    endif ()
    list(APPEND args "$<TARGET_FILE:${target}>")
  endforeach ()
  list(LENGTH targets count)
  # The nm CMake found for this toolchain (llvm-nm with clang), so a machine without binutils can run
  # the check; plain nm if it found none.
  set(nm nm)
  if (CMAKE_NM)
    set(nm "${CMAKE_NM}")
  endif ()
  set(stamp "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/toml_binary_check.stamp")
  add_custom_command(OUTPUT "${stamp}"
    COMMAND "${CMAKE_COMMAND}" -E env "NM=${nm}" bash "${EATLEAD_TOML_CHECK_SCRIPT}" ${args}
    COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
    DEPENDS ${targets} "${EATLEAD_TOML_CHECK_SCRIPT}"
    COMMENT "Checking the toml++ mode of ${count} binaries"
    VERBATIM)
  add_custom_target(eatlead_toml_check ALL DEPENDS "${stamp}")
endfunction()

if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
  cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL _eatlead_toml_check)
endif ()
