# tests/systemcore_status/: the parsers behind the Systemcore's HTTP status faces (hwmon, Wi-Fi AP).
# The clients' lwIP I/O is tests/netglue/'s.
set(STATUS ${SRC}/systemcore_status)
canary_add_test(test_hwmon_parse SOURCES test_hwmon_parse.c ${STATUS}/hwmon_parse.c
                INCLUDES ${STATUS} MSVC_DISABLE 4996)
canary_add_test(test_wifi_ap_parse SOURCES test_wifi_ap_parse.c ${STATUS}/wifi_ap_parse.c
                INCLUDES ${STATUS} MSVC_DISABLE 4996)
