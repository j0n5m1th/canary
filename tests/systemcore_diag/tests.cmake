# tests/systemcore_diag/: decode, formatting and retry/deadline policy for the Systemcore's NT4 hub
# and its UDP discovery reply. systemcore_diag_client.cpp's lwIP I/O is tests/netglue/'s.
set(DIAG ${SRC}/systemcore_diag)
# The decoder is three translation units sharing systemcore_diag_protocol_internal.h.
set(DIAG_PROTOCOL ${DIAG}/systemcore_diag_protocol.c ${DIAG}/systemcore_diag_protocol_announce.c
                  ${DIAG}/systemcore_diag_protocol_values.c)
canary_add_test(test_systemcore_diag_protocol
                SOURCES test_systemcore_diag_protocol.c ${DIAG_PROTOCOL}
                LIBS alerts_core INCLUDES ${DIAG} MSVC_DISABLE 4996)
# The src/systemcore_status/ parsers live in tests/systemcore_status/ with the package they
# parse; their clients' lwIP I/O is tests/netglue/'s.
# The readout presets' formatting; the protocol files are for systemcore_diag_format_bytes().
canary_add_test(test_systemcore_diag_readout
                SOURCES test_systemcore_diag_readout.c ${DIAG}/systemcore_diag_readout.c
                ${DIAG_PROTOCOL} LIBS alerts_core INCLUDES ${DIAG} MSVC_DISABLE 4996)
canary_add_test(test_canivore SOURCES test_canivore.cpp INCLUDES ${DIAG} MSVC_DISABLE 4996)
# Which on-demand hub topic groups are subscribed (pure, clock-free policy).
canary_add_test(test_hub_demand SOURCES test_hub_demand.cpp ${DIAG_PROTOCOL}
                LIBS alerts_core INCLUDES ${DIAG} MSVC_DISABLE 4996)
# /wd4127: the parked-state check compares a const against an enumerator.
canary_add_test(test_systemcore_diag_schedule SOURCES test_systemcore_diag_schedule.cpp
                INCLUDES ${DIAG} MSVC_DISABLE 4127)
