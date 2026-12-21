# Runs every case of test_user_flows, each in its own process (see sim_board.h: one world per
# process). Usage: cmake -DEXE=<path to test_user_flows> -P run_cases.cmake
# Fails if any case fails, after running them all so one run reports every broken workflow.

execute_process(COMMAND ${EXE} --list OUTPUT_VARIABLE case_list RESULT_VARIABLE list_result)
if(NOT list_result EQUAL 0)
  message(FATAL_ERROR "could not list the cases of ${EXE}")
endif()
string(REGEX REPLACE "\n" ";" cases "${case_list}")

set(failed "")
set(ran 0)
foreach(case IN LISTS cases)
  if(case STREQUAL "")
    continue()
  endif()
  math(EXPR ran "${ran} + 1")
  execute_process(COMMAND ${EXE} ${case} RESULT_VARIABLE result)
  if(NOT result EQUAL 0)
    list(APPEND failed ${case})
  endif()
endforeach()

if(ran EQUAL 0)
  message(FATAL_ERROR "no cases found in ${EXE}")
endif()
if(failed)
  message(FATAL_ERROR "${ran} cases run; failed: ${failed}")
endif()
message(STATUS "${ran} cases passed")
