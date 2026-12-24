// Test-only fake implementation of diagnostics.h and diagnostics_splash.h -- see
// fake_networktables_ws.c for why this exists: page_registry.cpp
// references these by name as WidgetDescriptor::provider function
// pointers, so the real symbols must exist to link, but their actual
// content doesn't matter for a memory/construction test -- only that a
// value is available, matching production's own behavior (every one of
// these always returns true with a real value; see src/main.cpp).

#include "diagnostics/diagnostics.h"

#include <cstring>

#include "widgets/lv_connection_splash.h"

namespace {
bool g_worst_case = false;
void fill(char *out, size_t out_size, const char *value) {
  std::strncpy(out, value, out_size - 1);
  out[out_size - 1] = '\0';
}
}  // namespace

// Test hook: the longest values the real providers can produce (src/main.cpp,
// networktables_ws.c), for the diagnostics page layout test.
void fake_diagnostics_set_worst_case(bool worst) {
  g_worst_case = worst;
}

// The connecting page's data: by default the board is on its second candidate (usb1) of three,
// four attempts in, with the USB link up -- the state the golden images and the layout tests
// show. fake_connection_status_set() replaces it; _reset() restores it.
namespace {
LVConnectionSplashModel default_connection_status() {
  LVConnectionSplashModel s = {};
  s.reconnecting = false;
  s.usb_ready = true;
  s.candidate_count = 3;
  s.current = 1;
  s.attempt = 4;
  s.seconds_left = 5;
  s.state = LVConnectionSplashState::kRetrying;
  s.candidates[0].label = "systemcore-usb0";
  std::strcpy(s.candidates[0].ip, "172.27.0.1");
  s.candidates[1].label = "systemcore-usb1";
  std::strcpy(s.candidates[1].ip, "172.26.0.1");
  s.candidates[2].label = "dev-host-dhcp";
  std::strcpy(s.candidates[2].ip, "172.28.5.2");
  std::strcpy(s.device_id, "3FA9C2");
  return s;
}
LVConnectionSplashModel g_connection_status = default_connection_status();

void fake_connection_splash_fetch(LVConnectionSplashModel *out) {
  *out = g_connection_status;
}
}  // namespace

void fake_connection_status_set(const LVConnectionSplashModel &snapshot) {
  g_connection_status = snapshot;
}
void fake_connection_status_reset() {
  g_connection_status = default_connection_status();
}
LVConnectionSplashModel fake_connection_status_default() {
  return default_connection_status();
}

// Stands in for src/diagnostics/connection_status.cpp's cold factory.
LVConnectionSplash *connection_splash_create(lv_obj_t *parent) {
  return LVConnectionSplash::create(parent, &fake_connection_splash_fetch);
}

bool diagnostics_provide_firmware_version(char *out, size_t out_size) {
  fill(out, out_size, g_worst_case ? "v0.1.0-dev (a1b2c3d)" : "v0.1.0 (a1b2c3d)");
  return true;
}

bool diagnostics_provide_uptime(char *out, size_t out_size) {
  fill(out, out_size, g_worst_case ? "12d 23h" : "2h 05m");
  return true;
}

bool diagnostics_provide_usb_ip(char *out, size_t out_size) {
  fill(out, out_size, "3FA9C2  172.28.5.1");
  return true;
}

bool diagnostics_provide_nt4_status(char *out, size_t out_size) {
  fill(out, out_size, "Connected");
  return true;
}

bool diagnostics_provide_nt4_diagnostics(char *out, size_t out_size) {
  fill(out, out_size,
       g_worst_case ? "F1234567 T123456 B1234567 A1234 V1234567 U12 E12 K256/256 X12 S14/14"
                    : "F4 T3 B1 A5 V2 U0 E0 K5/256 S5/12");
  return true;
}

bool diagnostics_provide_network_diag(char *out, size_t out_size) {
  fill(out, out_size, g_worst_case ? "systemcore-usb0 #12 (8s left)" : "dev-host-dhcp locked (#1)");
  return true;
}

bool diagnostics_provide_orientation(char *out, size_t out_size) {
  fill(out, out_size, "landscape");
  return true;
}

bool diagnostics_provide_touch_status(char *out, size_t out_size) {
  fill(out, out_size, "ok");
  return true;
}

bool diagnostics_provide_alerts_status(char *out, size_t out_size) {
  fill(out, out_size, "Connected");
  return true;
}
