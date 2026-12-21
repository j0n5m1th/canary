# src/debug_log.c is already compiled into nt4_core, so this reuses that library.
canary_add_test(test_debug_log SOURCES test_debug_log.c LIBS nt4_core MSVC_DISABLE 4996)
# The log calls as a release build (CANARY_RELEASE=1) sees them. Linked against nothing but Unity,
# not even debug_log.c, so any log call that survived the compile-out is an unresolved symbol.
canary_add_test(test_debug_log_release SOURCES test_debug_log_release.c DEFINES CANARY_RELEASE=1)
