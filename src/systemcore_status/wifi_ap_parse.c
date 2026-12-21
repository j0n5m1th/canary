#include "wifi_ap_parse.h"

#include <string.h>

static const char kSuffixKey[] = "\"ssid_suffix\":\"";
static const char kPasswordKey[] = "\"passphrase\":\"";

void wifi_ap_scan_init(wifi_ap_scan_t *scan) {
  memset(scan, 0, sizeof(*scan));
  scan->capturing = -1;
}

static bool window_ends_with(const wifi_ap_scan_t *scan, const char *key, size_t key_len) {
  return scan->window_len >= key_len &&
         memcmp(scan->window + scan->window_len - key_len, key, key_len) == 0;
}

// The closing quote: keep the value if it fit.
static void finish_value(wifi_ap_scan_t *scan) {
  if (!scan->overflow) {
    scan->value[scan->value_len] = '\0';
    if (scan->capturing == 0 && scan->value_len < WIFI_AP_SUFFIX_MAX) {
      memcpy(scan->suffix, scan->value, (size_t)scan->value_len + 1);
      scan->have_suffix = true;
    } else if (scan->capturing == 1) {
      memcpy(scan->password, scan->value, (size_t)scan->value_len + 1);
      scan->have_password = true;
    }
  }
  scan->capturing = -1;
  scan->window_len = 0;
}

void wifi_ap_scan_feed(wifi_ap_scan_t *scan, const char *data, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    const char c = data[i];
    if (scan->capturing >= 0) {
      if (scan->escape) {
        scan->escape = false;  // \" \\ \/ ...: the character itself
      } else if (c == '\\') {
        scan->escape = true;
        continue;
      } else if (c == '"') {
        finish_value(scan);
        continue;
      }
      if (scan->value_len < sizeof(scan->value) - 1) {
        scan->value[scan->value_len++] = c;
      } else {
        scan->overflow = true;
      }
      continue;
    }
    if (scan->window_len == sizeof(scan->window)) {
      memmove(scan->window, scan->window + 1, sizeof(scan->window) - 1);
      scan->window_len--;
    }
    scan->window[scan->window_len++] = c;
    if (window_ends_with(scan, kSuffixKey, sizeof(kSuffixKey) - 1)) {
      scan->capturing = 0;
    } else if (window_ends_with(scan, kPasswordKey, sizeof(kPasswordKey) - 1)) {
      scan->capturing = 1;
    }
    if (scan->capturing >= 0) {
      scan->value_len = 0;
      scan->overflow = false;
      scan->escape = false;
    }
  }
}

bool wifi_ap_format(const char *ip, const char *suffix, const char *password, char *out,
                    size_t out_size) {
  const char *const parts[3] = {ip, suffix, password};
  const char *const prefixes[3] = {"IP ", "SSID ", "PW "};
  size_t used = 0;
  bool any = false;
  if (out == NULL || out_size == 0) {
    return false;
  }
  out[0] = '\0';
  for (int i = 0; i < 3; ++i) {
    if (parts[i] == NULL || parts[i][0] == '\0') {
      continue;
    }
    const char *const separator = any ? "\n" : "";
    const size_t need = strlen(separator) + strlen(prefixes[i]) + strlen(parts[i]);
    if (used + need >= out_size) {
      break;  // does not fit: keep the parts that do
    }
    memcpy(out + used, separator, strlen(separator));
    used += strlen(separator);
    memcpy(out + used, prefixes[i], strlen(prefixes[i]));
    used += strlen(prefixes[i]);
    memcpy(out + used, parts[i], strlen(parts[i]));
    used += strlen(parts[i]);
    out[used] = '\0';
    any = true;
  }
  return any;
}

bool wifi_ap_scan_result(const wifi_ap_scan_t *scan, char *suffix, size_t suffix_size,
                         char *password, size_t password_size) {
  if (!scan->have_suffix || !scan->have_password) {
    return false;
  }
  if (suffix != NULL && suffix_size > 0) {
    strncpy(suffix, scan->suffix, suffix_size - 1);
    suffix[suffix_size - 1] = '\0';
  }
  if (password != NULL && password_size > 0) {
    strncpy(password, scan->password, password_size - 1);
    password[password_size - 1] = '\0';
  }
  return true;
}
