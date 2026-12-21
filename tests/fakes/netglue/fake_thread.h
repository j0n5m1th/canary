#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// An identifier of the calling thread, comparable with ==. Its own translation unit so that
// <windows.h> never meets the lwIP names (CLOSED, ESTABLISHED, ...) in fake_lwip.c.
uintptr_t fake_thread_current_id(void);
// Runs fn(arg) on a new thread and waits for it; returns 0 on success. For the fake's own
// self-test of its "same thread" rule.
int fake_thread_run_and_join(void (*fn)(void *), void *arg);

#ifdef __cplusplus
}
#endif
