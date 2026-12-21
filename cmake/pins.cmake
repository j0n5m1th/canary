# The third-party sources this repo fetches, pinned in ONE place. Included by all four CMake
# projects (CMakeLists.txt, tests/CMakeLists.txt, tools/lv_preview/CMakeLists.txt,
# tools/pagebuilder/CMakeLists.txt). Bump a commit here and nowhere else; the tool versions
# (Pico SDK, toolchain, picotool, Python, Ninja, CMake) live in versions.env, which
# canary_read_versions_env() below reads. tests/scripts/test_pins_single_source.py fails if either
# set of pins is copied into another file.
#
# Every source is pinned by commit hash (or an archive SHA-256), never by tag: a tag can be moved.
include_guard(GLOBAL)
include(FetchContent)

# LVGL v9.5.0
set(CANARY_LVGL_REPOSITORY https://github.com/lvgl/lvgl.git)
set(CANARY_LVGL_COMMIT 85aa60d18b3d5e5588d7b247abf90198f07c8a63)

# Unity v2.6.0 (host tests only). Commit read from a local FetchContent checkout whose
# `git describe --tags` was exactly v2.6.0.
set(CANARY_UNITY_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git)
set(CANARY_UNITY_COMMIT 860062d51b2e8a75d150337b63ca2a472840d13c)

# JPEGDEC (bitbank2, Apache-2.0), fetched by the firmware and the host test_camera_jpeg.
# Upstream master of 2026-11-14, 10 commits after the 1.8.5 release (2026-10-25): includes the
# "Fixed for multiple buffer overflow potential vulnerabilities" and invalid-component-count checks.
# The unfixed negative shifts in jpeg.inl (cc >> (iBitNum-5)) are still there.
set(CANARY_JPEGDEC_URL
    https://github.com/bitbank2/JPEGDEC/archive/ff585f2fd2bdc2c5776a368aaae818071e1b60a5.tar.gz)
set(CANARY_JPEGDEC_SHA256 47f9010370e4fe97f44ffaa9b18061f17aed0c7340bdd397d5de1fb85e399020)

# Declares lvgl at the pinned commit. The caller sets its LVGL options first, then calls
# FetchContent_MakeAvailable(lvgl).
macro(canary_declare_lvgl)
  FetchContent_Declare(
    lvgl
    GIT_REPOSITORY ${CANARY_LVGL_REPOSITORY}
    GIT_TAG        ${CANARY_LVGL_COMMIT}
  )
endmacro()

# Declares unity at the pinned commit. The caller then calls FetchContent_MakeAvailable(unity).
macro(canary_declare_unity)
  FetchContent_Declare(
    unity
    GIT_REPOSITORY ${CANARY_UNITY_REPOSITORY}
    GIT_TAG        ${CANARY_UNITY_COMMIT}
  )
endmacro()

# Fetches JPEGDEC; afterwards ${jpegdec_SOURCE_DIR}/src is the source. Only its src/ is used,
# compiled as part of the calling project (its own CMakeLists.txt targets ESP-IDF), so this
# populates the source without adding a subdirectory. An archive rather than a git clone: the repo
# carries an Xcode file whose path is too long for a default Windows checkout.
macro(canary_fetch_jpegdec)
  FetchContent_Declare(
    jpegdec
    URL      ${CANARY_JPEGDEC_URL}
    URL_HASH SHA256=${CANARY_JPEGDEC_SHA256}
    SOURCE_SUBDIR do-not-add-subdirectory
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(jpegdec)
endmacro()

# Reads <repo>/versions.env (plain KEY=value lines) into CANARY_<KEY> variables, e.g.
# CANARY_PICO_SDK_VERSION. Re-runs the configure when the file changes.
function(canary_read_versions_env)
  set(_file ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../versions.env)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_file})
  file(STRINGS ${_file} _lines REGEX "^[A-Za-z0-9_]+=")
  foreach(_line IN LISTS _lines)
    string(REGEX MATCH "^([A-Za-z0-9_]+)=(.*)$" _unused "${_line}")
    string(STRIP "${CMAKE_MATCH_2}" _value)
    set(CANARY_${CMAKE_MATCH_1} "${_value}" PARENT_SCOPE)
  endforeach()
endfunction()
