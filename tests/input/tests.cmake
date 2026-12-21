# tests/input/ mirrors src/input/: the pure hold decision. The router and the ring that use it are
# reached end to end through tests/behavior/test_user_flows.cpp.
canary_add_test(test_hold_decision SOURCES test_hold_decision.cpp)
