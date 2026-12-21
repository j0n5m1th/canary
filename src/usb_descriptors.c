#include "bsp/board_api.h"
#include <stdio.h>

#include "tusb.h"

#include "boot_trace.h"

extern uint8_t tud_network_mac_address[6];

// The network personality keeps the PID it has always had (0x4020: TinyUSB's formula with only
// ECM_RNDIS set): Windows ties its driver choice to VID/PID, so enabling the mass-storage class below must
// not move it. The log export mode is a different device and has its own.
#define USB_PID 0x4020
#define USB_PID_EXPORT 0x4021

enum {
  STRID_LANGID = 0,
  STRID_MANUFACTURER,
  STRID_PRODUCT,
  STRID_SERIAL,
  STRID_INTERFACE,
  STRID_MAC
};

enum { ITF_NUM_CDC = 0, ITF_NUM_CDC_DATA, ITF_NUM_TOTAL };

enum {
#if CFG_TUD_ECM_RNDIS
  CONFIG_ID_RNDIS = 0,
  CONFIG_ID_ECM = 1,
#else
  CONFIG_ID_NCM = 0,
#endif
  CONFIG_ID_COUNT
};

tusb_desc_device_t const desc_device = {.bLength = sizeof(tusb_desc_device_t),
                                        .bDescriptorType = TUSB_DESC_DEVICE,
#if CFG_TUD_NCM
                                        .bcdUSB = 0x0201,
#else
                                        .bcdUSB = 0x0200,
#endif
                                        .bDeviceClass = TUSB_CLASS_MISC,
                                        .bDeviceSubClass = MISC_SUBCLASS_COMMON,
                                        .bDeviceProtocol = MISC_PROTOCOL_IAD,
                                        .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
                                        .idVendor = 0xCafe,
                                        .idProduct = USB_PID,
                                        .bcdDevice = 0x0101,
                                        .iManufacturer = STRID_MANUFACTURER,
                                        .iProduct = STRID_PRODUCT,
                                        .iSerialNumber = STRID_SERIAL,
                                        .bNumConfigurations = CONFIG_ID_COUNT};

// The log export mode (src/log_store/log_export.cpp): after a reset the board is a read-only USB drive
// holding the saved support bundles, and nothing else. Chosen before tusb_init(), so the host sees one
// device or the other, never a composite (RNDIS must stay configuration #1 of the network device).
static bool s_export_mode = false;
void usb_set_export_mode(bool on) {
  s_export_mode = on;
}

tusb_desc_device_t const desc_device_export = {.bLength = sizeof(tusb_desc_device_t),
                                               .bDescriptorType = TUSB_DESC_DEVICE,
                                               .bcdUSB = 0x0200,
                                               .bDeviceClass = 0x00,
                                               .bDeviceSubClass = 0x00,
                                               .bDeviceProtocol = 0x00,
                                               .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
                                               .idVendor = 0xCafe,
                                               .idProduct = USB_PID_EXPORT,
                                               .bcdDevice = 0x0101,
                                               .iManufacturer = STRID_MANUFACTURER,
                                               .iProduct = STRID_PRODUCT,
                                               .iSerialNumber = STRID_SERIAL,
                                               .bNumConfigurations = 1};

uint8_t const *tud_descriptor_device_cb(void) {
  return s_export_mode ? (uint8_t const *)&desc_device_export : (uint8_t const *)&desc_device;
}

#define MAIN_CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_RNDIS_DESC_LEN)
#define ALT_CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_ECM_DESC_LEN)
#define NCM_CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_NCM_DESC_LEN)

#if CFG_TUSB_MCU == OPT_MCU_LPC175X_6X || CFG_TUSB_MCU == OPT_MCU_LPC177X_8X || \
    CFG_TUSB_MCU == OPT_MCU_LPC40XX
#define EPNUM_NET_NOTIF 0x81
#define EPNUM_NET_OUT 0x02
#define EPNUM_NET_IN 0x82
#elif CFG_TUSB_MCU == OPT_MCU_CXD56
#define EPNUM_NET_NOTIF 0x83
#define EPNUM_NET_OUT 0x02
#define EPNUM_NET_IN 0x81
#elif defined(TUD_ENDPOINT_ONE_DIRECTION_ONLY)
#define EPNUM_NET_NOTIF 0x81
#define EPNUM_NET_OUT 0x02
#define EPNUM_NET_IN 0x83
#else
#define EPNUM_NET_NOTIF 0x81
#define EPNUM_NET_OUT 0x02
#define EPNUM_NET_IN 0x82
#endif

#if CFG_TUD_ECM_RNDIS
static uint8_t const rndis_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(CONFIG_ID_RNDIS + 1, ITF_NUM_TOTAL, 0, MAIN_CONFIG_TOTAL_LEN, 0, 100),
    TUD_RNDIS_DESCRIPTOR(ITF_NUM_CDC, STRID_INTERFACE, EPNUM_NET_NOTIF, 8, EPNUM_NET_OUT,
                         EPNUM_NET_IN, CFG_TUD_NET_ENDPOINT_SIZE),
};

static uint8_t const ecm_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(CONFIG_ID_ECM + 1, ITF_NUM_TOTAL, 0, ALT_CONFIG_TOTAL_LEN, 0, 100),
    TUD_CDC_ECM_DESCRIPTOR(ITF_NUM_CDC, STRID_INTERFACE, STRID_MAC, EPNUM_NET_NOTIF, 64,
                           EPNUM_NET_OUT, EPNUM_NET_IN, CFG_TUD_NET_ENDPOINT_SIZE, CFG_TUD_NET_MTU),
};
#else
static uint8_t const ncm_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(CONFIG_ID_NCM + 1, ITF_NUM_TOTAL, 0, NCM_CONFIG_TOTAL_LEN, 0, 100),
    TUD_CDC_NCM_DESCRIPTOR(ITF_NUM_CDC, STRID_INTERFACE, STRID_MAC, EPNUM_NET_NOTIF, 64,
                           EPNUM_NET_OUT, EPNUM_NET_IN, CFG_TUD_NET_ENDPOINT_SIZE, CFG_TUD_NET_MTU),
};
#endif

static uint8_t const *const configuration_arr[2] = {
#if CFG_TUD_ECM_RNDIS
    [CONFIG_ID_ECM] = ecm_configuration, [CONFIG_ID_RNDIS] = rndis_configuration
#else
    [CONFIG_ID_NCM] = ncm_configuration
#endif
};

#define EXPORT_CONFIG_TOTAL_LEN (TUD_CONFIG_DESC_LEN + TUD_MSC_DESC_LEN)
static uint8_t const export_configuration[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, EXPORT_CONFIG_TOTAL_LEN, 0, 100),
    TUD_MSC_DESCRIPTOR(0, STRID_INTERFACE, 0x01, 0x81, 64),
};

uint8_t const *tud_descriptor_configuration_cb(uint8_t index) {
  if (s_export_mode) {
    return index == 0 ? export_configuration : NULL;
  }
  return (index < CONFIG_ID_COUNT) ? configuration_arr[index] : NULL;
}

static char const *string_desc_arr[] = {[STRID_LANGID] = (const char[]){0x09, 0x04},
                                        [STRID_MANUFACTURER] = "canary",
                                        [STRID_PRODUCT] = "RP2350 USB Ethernet",
                                        [STRID_SERIAL] = NULL,
                                        [STRID_INTERFACE] = "Canary Network Interface"};

// Sized for the post-mortem hang report (see src/boot_trace.h), which is
// considerably longer than any of the fixed strings below. A USB string
// descriptor may carry up to 126 characters, so this is still well within
// spec.
static uint16_t _desc_str[96 + 1];

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
  (void)langid;
  unsigned int chr_count = 0;

  switch (index) {
    case STRID_LANGID:
      memcpy(&_desc_str[1], string_desc_arr[0], 2);
      chr_count = 1;
      break;
    case STRID_SERIAL:
      chr_count = board_usb_get_serial(_desc_str + 1, 32);
      break;
    case STRID_MAC:
      for (unsigned i = 0; i < 6; i++) {
        _desc_str[1 + chr_count++] = "0123456789ABCDEF"[(tud_network_mac_address[i] >> 4) & 0xf];
        _desc_str[1 + chr_count++] = "0123456789ABCDEF"[(tud_network_mac_address[i] >> 0) & 0xf];
      }
      break;
    default: {
      if (!(index < sizeof(string_desc_arr) / sizeof(string_desc_arr[0])))
        return NULL;
      const char *str = string_desc_arr[index];
      if (s_export_mode && index == STRID_PRODUCT) {
        str = "Canary saved logs";
      } else if (s_export_mode && index == STRID_INTERFACE) {
        str = "Saved logs";
      }

      // Post-mortem channel for a hang (see src/boot_trace.h): when the
      // previous boot was killed by the watchdog, the checkpoint it last
      // reached is reported here instead of the plain manufacturer name.
      // A hung board has no network, no display and no UART -- but its
      // host still enumerates it and prints this in dmesg, which is the
      // only reason this channel exists.
      char hang_buf[96];
      if (index == STRID_MANUFACTURER) {
        const char *hang = boot_trace_last_hang();
        if (hang != NULL) {
          snprintf(hang_buf, sizeof(hang_buf), "HUNG:%s", hang);
          str = hang_buf;
        }
      }

      chr_count = strlen(str);
      size_t const max_count = sizeof(_desc_str) / sizeof(_desc_str[0]) - 1;
      if (chr_count > max_count)
        chr_count = max_count;
      for (size_t i = 0; i < chr_count; i++) {
        _desc_str[1 + i] = str[i];
      }
      break;
    }
  }

  _desc_str[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * chr_count + 2));
  return _desc_str;
}
