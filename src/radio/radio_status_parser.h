#pragma once

// Pure, host-testable parser for the FRC radio's (VH-109) own HTTP status
// endpoint -- `GET http://10.TE.AM.1/status`, a plain JSON object with no
// auth. This is the only place the radio's JSON shape is understood; the
// lwIP HTTP client (src/radio/radio_client.cpp) hands it a whole response
// body and reads back the fields the "Radio" page displays. Kept free of
// lwIP/NT4/LVGL exactly like src/pages/page_def_json.c and
// src/nt4/nt4_announce.c, so the JSON handling is exercised by
// tests/radio/test_radio_status_parser.cpp the same way those are.
//
// The real captured shape (team 1234 bench VH-109, firmware
// VH-109_2.0.1-02062026):
//
//   {
//     "mode": "TEAM_ROBOT_RADIO", "channel": "", "teamNumber": 1234,
//     "ssidSuffix": "test",
//     "networkStatus24": { "ssid": "FRC-TEAM-test", "isEnabled": true,
//       "isLinked": false, "dataAgeMs": 1000, "signalDbm": 0, "noiseDbm": 0,
//       "signalNoiseRatio": 0, "rxRateMbps": 0, "txRateMbps": 0,
//       "bandwidthUsedMbps": 0, ... },
//     "networkStatus6": { ...same shape, 6 GHz radio... },
//     "status": "ACTIVE", "version": "VH-109_2.0.1-02062026",
//     "sixGhzBypassed": false, "qosEnabled": true, "systemcoreEnabled": true
//   }
//
// Only the fields the page actually uses are extracted; every other member
// (including the secret "hashedWpaKey"/"wpaKeySalt", which must never be
// republished anywhere) is skipped without being interpreted, so an
// unknown or renamed field on a future firmware just gets skipped rather
// than failing the whole parse.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Longest string field kept (version "VH-109_2.0.1-02062026" is ~21, an
// SSID "FRC-TEAM-test" ~13; 48 leaves room for a longer team/SSID suffix).
#define RADIO_STATUS_STRING_MAX 48

// One band's (2.4 or 6 GHz) link state. `present` is true whenever the
// networkStatus24/networkStatus6 object was seen at all; each have_* flag
// says whether that individual field arrived, so a caller can tell "0"
// (a real reading) apart from "not reported" (field absent) -- the same
// distinction every other widget here draws between a value and a pending
// one.
typedef struct {
  bool present;
  bool have_ssid;
  char ssid[RADIO_STATUS_STRING_MAX];
  bool have_is_linked;
  bool is_linked;
  bool have_signal_dbm;
  int32_t signal_dbm;
  bool have_noise_dbm;
  int32_t noise_dbm;
  bool have_snr;
  int32_t signal_noise_ratio;
  bool have_rx_rate;
  double rx_rate_mbps;
  bool have_tx_rate;
  double tx_rate_mbps;
  bool have_bandwidth;
  double bandwidth_used_mbps;
  bool have_data_age;
  int32_t data_age_ms;
} radio_band_t;

typedef struct {
  bool have_status;
  char status[24];
  bool have_version;
  char version[RADIO_STATUS_STRING_MAX];
  bool have_team_number;
  int32_t team_number;
  bool have_band24;
  radio_band_t band24;
  bool have_band6;
  radio_band_t band6;
} radio_status_t;

typedef enum {
  RADIO_STATUS_PARSE_OK = 0,      // parsed a complete object (some fields may
                                  // still be absent -- check the have_* flags)
  RADIO_STATUS_PARSE_INCOMPLETE,  // ran out of bytes mid-value: feed more
                                  // and parse again (never returned by the
                                  // real client, which parses a whole body)
  RADIO_STATUS_PARSE_ERROR,       // malformed JSON: not a partial read
} radio_status_parse_result_t;

// Zeroes every field/flag. Call before a parse if reusing a struct;
// radio_status_parse() resets it itself, so callers can skip this.
void radio_status_parse_reset(radio_status_t *out);

// Parses a whole JSON object from json[0..len). Returns OK on a complete
// object, INCOMPLETE if it ends mid-token, ERROR if malformed. `out` is
// always reset first.
radio_status_parse_result_t radio_status_parse(const char *json, size_t len, radio_status_t *out);

// True when `st` holds enough to show even though the parse ended INCOMPLETE (a body longer than
// the caller's buffer, cut off after its leading fields): the status string was read in full.
bool radio_status_usable_when_truncated(const radio_status_t *st);

// Derives the radio's own address (10.TE.AM.1) from the Systemcore's eth0
// address (10.TE.AM.2) -- the same TE.AM split the bridge script and the
// firewall scripts use. The board can't read the team number off its own
// USB-side address (172.27.0.2), so the Systemcore's eth0 address (learned
// over phone-home) is the source. Returns false (writes nothing) unless
// eth0_ip is a dotted quad on the 10.x.x.x FRC segment.
bool radio_derive_ip_from_eth0(const char *eth0_ip, char *out, size_t out_size);

// Which band the "Radio" page's per-band rows (SSID/Signal/SNR/Bandwidth)
// read. Tiebreak, checked in this order:
//   1. 2.4 GHz, if it's linked (isLinked true) -- wins even if 6 GHz is
//      *also* linked (a real VH-109 only ever associates one band at a
//      time, so this case is theoretical, but the order is fixed rather
//      than left to whichever field happened to be seen last).
//   2. 6 GHz, if it's linked and 2.4 GHz is not -- "enabled" alone never
//      qualifies a band; only isLinked does.
//   3. Neither linked: falls back to band24 (if the object was present at
//      all), else band6, else NULL -- so SSID/signal still show *something*
//      informative while unassociated, rather than going blank.
// radio_status_active_band_label() drives the "Band" row specifically and
// does NOT take step 3's fallback: it returns "none" whenever neither band
// is actually linked, even though the other rows are still showing band24's
// (or band6's) unlinked data via step 3 above.
const radio_band_t *radio_status_active_band(const radio_status_t *st);
const char *radio_status_active_band_label(const radio_status_t *st);

#ifdef __cplusplus
}
#endif
