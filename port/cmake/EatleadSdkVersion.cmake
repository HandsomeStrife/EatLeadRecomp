# The ReXGlue SDK version this port needs.
#
# The SDK takes its version from git describe on the fork: v0.13.1 plus N commits of ours reports
# 0.13.1.N. So the base must match exactly and N is our patch count. A plain release (0.13.1),
# a later release without our patches (0.14.0) and a source copy without git (0.13.0.0) are all
# refused.
#
# When the submodule pin moves, update these to match `git describe --tags` of the pinned commit.
set(EATLEAD_SDK_BASE_VERSION 0.13.1)
# 15 (v0.13.1-15-gaf22f27, fork eatlead/main-next): the decal depth-bias fix, the pipeline precompile
# hold and progress API with its getters, the input lock-order fix and its comment, the FidelityFX
# presenter effects, the display gamma type and power settings with their test, and the four merges
# that brought them in.
set(EATLEAD_SDK_MIN_PATCHES 15)

# eatlead_check_sdk_version(<version> <prefix> <out_var>)
# Sets <out_var> to an empty string when <version> is the base plus at least the patches we need,
# or else to the error message to show.
function (eatlead_check_sdk_version version prefix out_var)
  set(base "${EATLEAD_SDK_BASE_VERSION}")
  set(need "${EATLEAD_SDK_MIN_PATCHES}")
  set(have_base "")
  set(have_patches 0)
  if (version MATCHES "^([0-9]+\\.[0-9]+\\.[0-9]+)(\\.([0-9]+))?")
    set(have_base "${CMAKE_MATCH_1}")
    if (CMAKE_MATCH_3)
      set(have_patches "${CMAKE_MATCH_3}")
    endif ()
  endif ()

  if (have_base STREQUAL base AND have_patches GREATER_EQUAL need)
    set(${out_var} "" PARENT_SCOPE)
    return()
  endif ()

  if (NOT have_base STREQUAL base)
    set(what "it is based on version ${have_base}, not ${base}")
    if (have_base STREQUAL "")
      set(what "its version can't be read")
    endif ()
  elseif (have_patches EQUAL 0)
    set(what "it is the plain ${base} release, without any of our patches")
  else ()
    set(what "it has only ${have_patches} of our patches")
  endif ()
  string(CONCAT message
      "The ReXGlue SDK at\n  ${prefix}\nis version ${version}, but this port needs version ${base} "
      "with at least ${need} of our patches (reported as ${base}.${need} or a higher last number), "
      "and ${what}. Without our patches the game still builds, but bugs we fixed, such as the "
      "flickering labels, come back.\n"
      "To fix it, build the SDK this port pins with scripts/build-sdk.sh (Linux) or "
      "scripts/build-sdk.ps1 (Windows) and configure again. If you pass "
      "-DEATLEAD_REXGLUE_PREFIX, point it at an SDK built from the pinned commit or later.\n"
      "An SDK built from a copy without git history reports a version like 0.13.0.0 and is "
      "refused too: build it from a git clone with its tags.")
  set(${out_var} "${message}" PARENT_SCOPE)
endfunction ()
