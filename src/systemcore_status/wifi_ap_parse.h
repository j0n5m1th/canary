#pragma once

// A pure, host-tested scanner for the Systemcore's WiFi access point settings: the response of GET /api/wifi
// on its diagnostics service (port 4800), the same call its web dashboard makes to show the AP password. It
// reads two string members and ignores the rest:
//
//   {"channel":0,...,"passphrase":"1c3a4103",...,"ssid":"SYSTEMCORE-9C306A2A",...,"ssid_suffix":"9C306A2A",...}
//
// The AP password is a safety measure, not a secret: the Systemcore shows it in plain text on its own display
// and on the dashboard, so anyone who can touch the board is meant to be able to read it. Fed the HTTP
// response body in whatever pieces TCP delivers it, so no body buffer is needed.

#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WIFI_AP_SUFFIX_MAX 24    // incl. the terminator; a longer value is dropped, not cut
#define WIFI_AP_PASSWORD_MAX 68  // WPA2 passphrases are at most 63 characters

typedef struct {
  char window[16];  // the most recent characters, to match a key split across two pieces
  unsigned char window_len;
  signed char capturing;  // -1: not inside a wanted value; 0: the suffix; 1: the password
  bool escape;            // the previous character was a backslash
  bool overflow;          // the value being read is too long to keep
  char value[WIFI_AP_PASSWORD_MAX];
  unsigned char value_len;
  char suffix[WIFI_AP_SUFFIX_MAX];
  char password[WIFI_AP_PASSWORD_MAX];
  bool have_suffix;
  bool have_password;
} wifi_ap_scan_t;

void wifi_ap_scan_init(wifi_ap_scan_t *scan);
void wifi_ap_scan_feed(wifi_ap_scan_t *scan, const char *data, size_t len);
// True once both values were seen (call after the whole response was fed). Either output may be NULL.
bool wifi_ap_scan_result(const wifi_ap_scan_t *scan, char *suffix, size_t suffix_size,
                         char *password, size_t password_size);

// The Factory page's WiFi row: IP <ip>/SSID <suffix>/PW <password>, one per line, leaving out whichever of the three is
// NULL or empty (the IP comes from the phone-home reply, the other two from /api/wifi, and they arrive
// independently). Returns false, writing nothing, when all three are missing.
bool wifi_ap_format(const char *ip, const char *suffix, const char *password, char *out,
                    size_t out_size);

#ifdef __cplusplus
}
#endif
