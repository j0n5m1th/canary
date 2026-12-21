# Pure JSON parsing of the FRC radio's /status (the lwIP transport, and the poll/retry/timeout rules
# in src/network/http_poller.cpp, are tests/netglue/'s).
canary_add_test(test_radio_status_parser
                SOURCES test_radio_status_parser.cpp ${SRC}/radio/radio_status_parser.c
                INCLUDES ${SRC}/radio MSVC_DEFINES _CRT_SECURE_NO_WARNINGS)
