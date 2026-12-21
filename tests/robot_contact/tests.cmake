# tests/robot_contact/ covers the Robot-contact lock (src/robot_contact/, ADR 0007): the pure decode of
# the ControlWord and the lock's rules (no NT4, no hardware), and the NT4 plumbing that derives both
# and answers the gate, against the NT4 fake and the fake Pico clock.
foreach(t test_robot_state test_robot_contact_lock)
  canary_add_test(${t} SOURCES ${t}.cpp ${CONTROL_WORD})
endforeach()
canary_add_test(test_robot_contact
                SOURCES test_robot_contact.cpp ${SRC}/robot_contact/robot_contact.cpp
                ${SRC}/debug_log.c ${FAKE_NT4} ${CONTROL_WORD} INCLUDES ${FAKES} ${FAKES}/pico_sdk
                MSVC_DISABLE 4996 4244)
