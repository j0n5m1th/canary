#include "diagnostics/pc_sample.h"

#if CANARY_PC_SAMPLE

#include <stdio.h>

#include "pico/stdlib.h"
#include "hardware/irq.h"
#include "hardware/timer.h"

#include "debug_log.h"
#include "debug_log_udp.h"

#ifndef CANARY_PC_SAMPLE_COUNT
#define CANARY_PC_SAMPLE_COUNT 512
#endif
#define PC_SAMPLE_COUNT CANARY_PC_SAMPLE_COUNT
#define PC_SAMPLE_RATE_HZ 2000
#define PC_SAMPLES_PER_LINE 20

static uint32_t s_pc_samples[PC_SAMPLE_COUNT];
static volatile uint32_t s_pc_sample_count = PC_SAMPLE_COUNT;  // Full = not sampling.
static uint32_t s_pc_sample_dumped = 0;
static uint32_t s_pc_sample_round = 0;
static uint s_pc_sample_alarm = 0;

extern "C" void __not_in_flash_func(pc_sample_isr_record)(const uint32_t *frame) {
  timer0_hw->intr = 1u << s_pc_sample_alarm;
  const uint32_t n = s_pc_sample_count;
  if (n < PC_SAMPLE_COUNT) {
    s_pc_samples[n] = frame[6];  // The stacked return address: the interrupted PC.
    s_pc_sample_count = n + 1;
    timer0_hw->alarm[s_pc_sample_alarm] = timer0_hw->timerawl + 1000000 / PC_SAMPLE_RATE_HZ;
  }
}

// Finds the exception frame (on whichever stack was active; EXC_RETURN bit 2
// says which) and hands it to pc_sample_isr_record(). Naked because a normal
// prologue would move the stack pointer first.
extern "C" void __attribute__((naked, noinline, section(".time_critical.pc_sample_isr")))
pc_sample_isr(void) {
  __asm volatile(
      "tst lr, #4\n"
      "ite eq\n"
      "mrseq r0, msp\n"
      "mrsne r0, psp\n"
      "b pc_sample_isr_record\n");
}

static void pc_sample_start_round(void) {
  s_pc_sample_dumped = 0;
  s_pc_sample_count = 0;
  timer0_hw->alarm[s_pc_sample_alarm] = timer0_hw->timerawl + 1000000 / PC_SAMPLE_RATE_HZ;
}

void pc_sample_init(void) {
  s_pc_sample_alarm = (uint)timer_hardware_alarm_claim_unused(timer0_hw, true);
  const uint irq = timer_hardware_alarm_get_irq_num(timer0_hw, s_pc_sample_alarm);
  irq_set_exclusive_handler(irq, pc_sample_isr);
  irq_set_priority(irq, PICO_HIGHEST_IRQ_PRIORITY);
  hw_set_bits(&timer0_hw->inte, 1u << s_pc_sample_alarm);
  irq_set_enabled(irq, true);
  pc_sample_start_round();
}

// Called once per main-loop iteration: sends one line of a full buffer.
void __not_in_flash_func(pc_sample_poll)(void) {
  if (s_pc_sample_count < PC_SAMPLE_COUNT || !debug_log_udp_queue_idle()) {
    return;
  }
  char line[200];
  int len = snprintf(line, sizeof(line), "[pcs] %lu %lu", (unsigned long)s_pc_sample_round,
                     (unsigned long)(s_pc_sample_dumped / PC_SAMPLES_PER_LINE));
  for (int i = 0; i < PC_SAMPLES_PER_LINE && s_pc_sample_dumped < PC_SAMPLE_COUNT; ++i) {
    len += snprintf(line + len, sizeof(line) - (size_t)len, " %08lx",
                    (unsigned long)s_pc_samples[s_pc_sample_dumped++]);
  }
  debug_log_trace_linef("%s", line);
  if (s_pc_sample_dumped >= PC_SAMPLE_COUNT) {
    ++s_pc_sample_round;
    pc_sample_start_round();
  }
}
#endif  // CANARY_PC_SAMPLE
