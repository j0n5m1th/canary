#include "fake_tusb.h"

#include "tusb.h"

static int s_ready = 1;
static int s_can_xmit = 1;
static unsigned s_xmit;
static unsigned s_renew;
static unsigned s_task;
static int s_busy_after_xmit;
static void (*s_xmit_hook)(void *ref, unsigned short len);
static void (*s_task_hook)(void);

void fake_tusb_reset(void) {
  s_ready = 1;
  s_can_xmit = 1;
  s_xmit = 0;
  s_renew = 0;
  s_task = 0;
  s_busy_after_xmit = 0;
  s_xmit_hook = 0;
  s_task_hook = 0;
}
void fake_tusb_set_ready(int ready) {
  s_ready = ready;
}
void fake_tusb_set_can_xmit(int can_xmit) {
  s_can_xmit = can_xmit;
}
unsigned fake_tusb_xmit_count(void) {
  return s_xmit;
}
unsigned fake_tusb_recv_renew_count(void) {
  return s_renew;
}

bool tud_ready(void) {
  return s_ready != 0;
}
bool tud_network_can_xmit(uint16_t size) {
  (void)size;
  return s_can_xmit != 0;
}
void tud_network_xmit(void *ref, uint16_t arg) {
  ++s_xmit;
  if (s_xmit_hook != 0) {
    s_xmit_hook(ref, arg);
  }
  if (s_busy_after_xmit) {
    s_can_xmit = 0;
  }
}
unsigned fake_tusb_task_count(void) {
  return s_task;
}
void fake_tusb_set_xmit_hook(void (*hook)(void *ref, unsigned short len)) {
  s_xmit_hook = hook;
}
void fake_tusb_set_busy_after_xmit(int busy_after_xmit) {
  s_busy_after_xmit = busy_after_xmit;
}
void fake_tusb_set_task_hook(void (*hook)(void)) {
  s_task_hook = hook;
}
void tud_task(void) {
  ++s_task;
  if (s_task_hook != 0) {
    s_task_hook();
  }
}
void tud_network_recv_renew(void) {
  ++s_renew;
}
