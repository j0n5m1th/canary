// Test-only fake implementation of radio/radio_client.h -- same reasoning
// as fake_systemcore_diag_client.cpp: page_registry.cpp references these
// by name as WidgetDescriptor::provider function pointers, so the real
// symbols must exist to link, but their actual content doesn't matter for
// a memory/construction test -- only that a value is available, matching
// production's own behavior once the first radio fetch has succeeded.
// radio_client_init()/_poll() aren't called by anything under test here
// (nothing drives the real lwIP HTTP transport in a host build), so
// they're stubbed as no-ops.

#include "radio/radio_client.h"

#include <cstring>

namespace {
void fill(char *out, size_t out_size, const char *value) {
  std::strncpy(out, value, out_size - 1);
  out[out_size - 1] = '\0';
}
}  // namespace

void radio_client_init() {}
void radio_client_poll() {}

bool radio_provide_reachable(char *out, size_t out_size) {
  fill(out, out_size, "Yes");
  return true;
}

bool radio_provide_status(char *out, size_t out_size) {
  fill(out, out_size, "ACTIVE");
  return true;
}

bool radio_provide_version(char *out, size_t out_size) {
  fill(out, out_size, "VH-109_2.0.1-02062026");
  return true;
}

bool radio_provide_band(char *out, size_t out_size) {
  fill(out, out_size, "2.4GHz");
  return true;
}

bool radio_provide_ssid(char *out, size_t out_size) {
  fill(out, out_size, "FRC-TEAM-test");
  return true;
}

bool radio_provide_signal(char *out, size_t out_size) {
  fill(out, out_size, "-47 dBm");
  return true;
}

bool radio_provide_snr(char *out, size_t out_size) {
  fill(out, out_size, "45 dB");
  return true;
}

namespace {
bool g_has_bandwidth = false;
double g_bandwidth = 0.0;
}  // namespace

void fake_radio_set_bandwidth(bool has, double mbps) {
  g_has_bandwidth = has;
  g_bandwidth = mbps;
}

bool radio_provide_bandwidth_mbps(double *mbps) {
  if (!g_has_bandwidth) {
    return false;
  }
  *mbps = g_bandwidth;
  return true;
}

bool radio_provide_trip(char *out, size_t out_size) {
  fill(out, out_size, "12.4 ms");
  return true;
}
