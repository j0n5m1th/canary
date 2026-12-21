#pragma once

// Codegen hints that host compilers (MSVC) spell differently or ignore. noinline keeps a shared
// helper from being copied into each caller on the firmware, where SRAM is the scarce resource.
#if defined(__GNUC__)
#define CANARY_NOINLINE __attribute__((noinline))
#else
#define CANARY_NOINLINE
#endif

// Puts a constant table in RAM on the firmware (the SDK's __not_in_flash("group"): the linker script
// gathers .time_critical* into .data, copied to SRAM at boot) so a hot loop's reads of it never go
// through the 16 KB flash cache. Plain data on the host. `group` names the section.
#if defined(__GNUC__) && defined(__arm__)
#define CANARY_IN_RAM(group) __attribute__((section(".time_critical." group)))
#else
#define CANARY_IN_RAM(group)
#endif
