# tests/boards/amoled164/: the pure layer of the AMOLED board (src/boards/amoled164/board_amoled164.cpp itself needs the SDK).
canary_add_test(test_amoled164_mappings SOURCES test_amoled164_mappings.cpp
                INCLUDES ${BOARDS_DIR}/amoled164)
