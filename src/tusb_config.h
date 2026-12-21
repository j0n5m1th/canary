#ifndef _TUSB_CONFIG_H_
#define _TUSB_CONFIG_H_

#ifdef __cplusplus
extern "C" {
#endif

#include "lwipopts.h"

#ifndef BOARD_TUD_RHPORT
#define BOARD_TUD_RHPORT 0
#endif

#ifndef BOARD_TUD_MAX_SPEED
#define BOARD_TUD_MAX_SPEED OPT_MODE_DEFAULT_SPEED
#endif

#ifndef CFG_TUSB_MCU
#error CFG_TUSB_MCU must be defined
#endif

#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS OPT_OS_NONE
#endif

// Forced off, not merely defaulted off.
//
// The Pico SDK's TinyUSB CMake support defines CFG_TUSB_DEBUG=1 on the
// compiler command line for any non-Release build ("Compiling TinyUSB with
// CFG_TUSB_DEBUG=1" in the configure output), which a plain `#ifndef`
// here cannot override. That is not a harmless extra log: TinyUSB's
// tu_printf resolves to plain printf, and this firmware's stdio is a
// *blocking* UART at 115200 baud (see CMakeLists.txt's
// pico_enable_stdio_uart). usbd.c alone has 41 active log sites at level
// 1, including one in usbd_edpt_xfer() that runs on every single
// transfer, so each USB operation stalls for milliseconds inside the
// device stack waiting on the UART FIFO.
//
// This firmware is a USB-Ethernet device whose entire job happens over
// that stack, so debug logging belongs behind a deliberate opt-in, never
// switched on as a side effect of the build type.
#undef CFG_TUSB_DEBUG
#define CFG_TUSB_DEBUG 0

#define CFG_TUD_ENABLED 1
#define CFG_TUD_MAX_SPEED BOARD_TUD_MAX_SPEED

#ifndef CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_SECTION
#endif

#ifndef CFG_TUSB_MEM_ALIGN
#define CFG_TUSB_MEM_ALIGN __attribute__((aligned(4)))
#endif

#define CFG_TUD_NCM_IN_NTB_MAX_SIZE (2 * TCP_MSS + 100)
#define CFG_TUD_NCM_OUT_NTB_MAX_SIZE (2 * TCP_MSS + 100)
#ifndef CFG_TUD_NCM_OUT_NTB_N
#define CFG_TUD_NCM_OUT_NTB_N 1
#endif
#ifndef CFG_TUD_NCM_IN_NTB_N
#define CFG_TUD_NCM_IN_NTB_N 1
#endif

#ifndef CFG_TUD_ENDPOINT0_SIZE
#define CFG_TUD_ENDPOINT0_SIZE 64
#endif

#define CFG_TUD_ECM_RNDIS 1

// The log export mode (src/log_store/log_export.cpp) is a mass-storage-only device selected before USB
// starts; the class driver is compiled in either way. 512 bytes is one sector.
#define CFG_TUD_MSC 1
#define CFG_TUD_MSC_EP_BUFSIZE 512
#define CFG_TUD_NCM (1 - CFG_TUD_ECM_RNDIS)

#ifdef __cplusplus
}
#endif

#endif
