# tests/alerts/ mirrors src/alerts/: pure protocol logic, no lwIP. The alerts come from the
# diagnostics hub (alerts_hub.c, fed by systemcore_diag_client.cpp, whose lwIP I/O is netglue's).
foreach(t test_alerts_protocol test_alerts_table test_alerts_hub)
  canary_add_test(${t} SOURCES ${t}.c LIBS alerts_core)
endforeach()
# The widgets-facing adapters (src/alerts/alerts_providers.cpp). The widget sources are
# linked only so the cold factories in that translation unit resolve; the test itself
# never builds a widget -- tests/widgets/ has the widget tests.
canary_add_test(test_alerts_providers
                SOURCES test_alerts_providers.cpp ${SRC}/alerts/alerts_providers.cpp
                ${SRC}/widgets/lv_alerts_list.cpp ${SRC}/widgets/lv_key_value.cpp
                ${SRC}/widgets/lv_card_row.cpp
                ${SRC}/widgets/lv_alert_count.cpp ${SRC}/widgets/lv_polled_key_value.cpp
                ${SRC}/widgets/lv_click_guard.cpp
                LIBS alerts_core INCLUDES ${FAKES} MSVC_DISABLE 4996 4244)
if (MSVC)  # strcat in the test's own buffer building; built at MSVC's default level before
  target_compile_options(test_alerts_hub PRIVATE /wd4996)
endif()
