# tests/wpilib/: the packed HAL ControlWord decode, independent of the NT4 transport.
canary_add_test(test_control_word SOURCES test_control_word.c ${CONTROL_WORD} INCLUDES ${SRC}/wpilib)
