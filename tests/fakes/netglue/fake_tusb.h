#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void fake_tusb_reset(void);  // ready, can_xmit true, counters zero
void fake_tusb_set_ready(int ready);
void fake_tusb_set_can_xmit(int can_xmit);
unsigned fake_tusb_xmit_count(void);
unsigned fake_tusb_recv_renew_count(void);
unsigned fake_tusb_task_count(void);

// tud_network_xmit() hands the frame (ref, len) to TinyUSB, which then calls the application's
// tud_network_xmit_cb(dst, ref, len) to copy it out. The fake cannot call that itself (not every
// test defines it), so a test registers a hook that does.
void fake_tusb_set_xmit_hook(void (*hook)(void *ref, unsigned short len));
// After each tud_network_xmit() the single transmit buffer is busy: can_xmit reads false until the
// test sets it true again (the RNDIS class has exactly one buffer).
void fake_tusb_set_busy_after_xmit(int busy_after_xmit);
// Runs inside every tud_task() (a test calls the application from it to model re-entry).
void fake_tusb_set_task_hook(void (*hook)(void));

#ifdef __cplusplus
}
#endif
