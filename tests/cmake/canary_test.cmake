# The two helpers every host test is declared with. Adding a test is one line in its directory's
# tests.cmake:
#   canary_add_test(test_thing SOURCES test_thing.cpp ${SRC}/thing/thing.cpp LIBS nt4_core)
#
# canary_add_test(<name>
#   SOURCES <files>        relative paths are relative to the tests.cmake that calls this
#   [LIBS <targets>]       linked after Unity; every target already gets lvgl via theme_canary
#   [INCLUDES <dirs>]      searched before ${SRC}, which every target always has
#   [PROFILE <dir>]        a display profile (tests/fakes/boards/<name>_board/): its board_config.h is found
#                          before the default board's, for this target only
#   [DEFINES <defs>]       [MSVC_DEFINES <defs>]   [MSVC_DISABLE <warning numbers, e.g. 4996 4244>]
#   [TIMEOUT <seconds>]    [RUNNER <script.cmake>]  ctest runs `cmake -DEXE=<test> -P <script>`
#   [BENCH])               a runtime benchmark: built, but no Unity and no ctest entry
# The ctest entry is named <name> and runs the executable in its own build directory. CTest LABELS
# come from behavior_labels.cmake (generated from the // BEHAVIOR: tags), not from here.

# Warning level of every test target and test library (the sanitizer and /WX or -Werror options are
# set for the whole project in tests/CMakeLists.txt).
add_library(canary_test_warnings INTERFACE)
if (MSVC)
  target_compile_options(canary_test_warnings INTERFACE /W4)
else()
  # Descriptor tables list only their leading members, as the firmware build allows: -Wextra would
  # flag every generated page_registry.cpp row and hundreds of test descriptors. After -Wextra, as
  # Clang honors the last option.
  target_compile_options(canary_test_warnings INTERFACE -Wall -Wextra -Wno-missing-field-initializers)
endif()

# Shared by both helpers: MSVC_DEFINES / MSVC_DISABLE onto <target> (the MSVC-only switches).
function(_canary_msvc_options target)
  cmake_parse_arguments(M "" "" "DEFINES;DISABLE" ${ARGN})
  if (MSVC)
    target_compile_definitions(${target} PRIVATE ${M_DEFINES})
    foreach(warning ${M_DISABLE})
      target_compile_options(${target} PRIVATE /wd${warning})
    endforeach()
  endif()
endfunction()

function(_canary_absolute out)
  set(paths)
  foreach(path ${ARGN})
    if (NOT IS_ABSOLUTE "${path}")
      set(path "${CMAKE_CURRENT_LIST_DIR}/${path}")
    endif()
    list(APPEND paths "${path}")
  endforeach()
  set(${out} "${paths}" PARENT_SCOPE)
endfunction()

function(canary_add_test name)
  cmake_parse_arguments(T "BENCH" "TIMEOUT;RUNNER;PROFILE" "SOURCES;LIBS;INCLUDES;DEFINES;MSVC_DEFINES;MSVC_DISABLE" ${ARGN})
  _canary_absolute(sources ${T_SOURCES})
  add_executable(${name} ${sources})
  if (MSVC)
    # No dialog box when a test fails the way only Windows notices (see the file).
    target_sources(${name} PRIVATE ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/no_os_dialogs.c)
  endif()
  target_include_directories(${name} PRIVATE ${T_INCLUDES} ${TOP_SRC_DIR})
  if (T_PROFILE)
    target_include_directories(${name} BEFORE PRIVATE ${T_PROFILE})
  endif()
  target_compile_definitions(${name} PRIVATE ${T_DEFINES})
  target_link_libraries(${name} PRIVATE ${T_LIBS} canary_test_warnings)
  _canary_msvc_options(${name} DEFINES ${T_MSVC_DEFINES} DISABLE ${T_MSVC_DISABLE})
  if (T_BENCH)
    return()
  endif()
  target_link_libraries(${name} PRIVATE unity)
  if (T_RUNNER)
    add_test(NAME ${name} COMMAND ${CMAKE_COMMAND} -DEXE=$<TARGET_FILE:${name}> -P ${T_RUNNER})
  else()
    add_test(NAME ${name} COMMAND ${name})
  endif()
  if (T_TIMEOUT)
    set_tests_properties(${name} PROPERTIES TIMEOUT ${T_TIMEOUT})
  endif()
endfunction()

# canary_add_library(<name> SOURCES <files> [PUBLIC_INCLUDES <dirs>] [PUBLIC_DEFINES <defs>]
#                    [LIBS <targets>] [PROFILE <dir>] [MSVC_DEFINES <defs>] [MSVC_DISABLE <numbers>])
# A static library the tests share. Warnings, MSVC switches, sources and PROFILE as for
# canary_add_test; a test links a PROFILE library only with the same PROFILE.
function(canary_add_library name)
  cmake_parse_arguments(L "" "PROFILE" "SOURCES;PUBLIC_INCLUDES;PUBLIC_DEFINES;LIBS;MSVC_DEFINES;MSVC_DISABLE" ${ARGN})
  _canary_absolute(sources ${L_SOURCES})
  add_library(${name} STATIC ${sources})
  if (L_PROFILE)
    target_include_directories(${name} BEFORE PRIVATE ${L_PROFILE})
  endif()
  target_include_directories(${name} PUBLIC ${L_PUBLIC_INCLUDES})
  target_compile_definitions(${name} PUBLIC ${L_PUBLIC_DEFINES})
  target_link_libraries(${name} PUBLIC ${L_LIBS})
  target_link_libraries(${name} PRIVATE canary_test_warnings)
  _canary_msvc_options(${name} DEFINES ${L_MSVC_DEFINES} DISABLE ${L_MSVC_DISABLE})
endfunction()
