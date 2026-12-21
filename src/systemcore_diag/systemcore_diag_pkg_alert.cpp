// The package alert on the Systemcore's hub -- the one job of this file: what pkg_version_client.cpp
// found about the page builder package (pkg_version/pkg_version.h) is kept in this board's own alerts
// table and published on the hub as a standard alert, so the Driver Station and the page builder read
// it like any other; the hub time base the published values are stamped with is published from here
// too (its NT4 time ping). It sends on the Hub link
// (hub_link.h) and waits for the alerts snapshot (systemcore_diag_alerts.h). Nothing here is hot code: like the rest of this
// directory it is on no text_excludes list and runs from flash.

#include <cstdio>
#include <cstring>

#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "uptime_ms.h"

#include "alerts/alerts_hub.h"
#include "alerts/alerts_table.h"
#include "debug_log.h"
#include "robot_contact/robot_contact.h"
#include "pkg_version/pkg_version.h"
#include "systemcore_diag_client.h"
#include "hub_link.h"
#include "systemcore_diag_alerts.h"
#include "systemcore_diag_pkg_alert.h"
#include "systemcore_diag_protocol.h"

namespace {

// The package alert's hub state (systemcore_diag_pkg_alert_poll): what is published on this hub connection, and the hub's
// time base measured on it. Both die with the connection (hub_link::close()).
pkg_hub_state_t s_pkg_hub;
// How many sends of the current plan the hub link already accepted: a send the TCP buffer refused
// (ERR_MEM) leaves the plan to be carried on from there at the next poll, never from its first send (a
// topic published twice). Once one is, the plan is the snapshot below, whatever the wanted alert becomes
// meanwhile: it finishes as planned (s_pkg_hub then knows what is published) and the next poll plans
// against the new want. Cleared when the plan is done or the link closes.
uint8_t s_pkg_steps_done;
pkg_hub_plan_t s_pkg_plan;  // the plan being carried out, valid while s_pkg_steps_done > 0
int s_pkg_plan_level;       // the level it publishes
// The want changed after the plan had begun, so the text it sent may no longer be the wanted one.
bool s_pkg_text_stale;
pkg_hub_clock_t s_hub_clock;
bool s_hub_clock_ping_sent;
uint32_t s_hub_clock_ping_at_ms;

uint64_t local_us() {
  return to_us_since_boot(get_absolute_time());
}

// The page builder package's version-mismatch alert (pkg_version.h), which pkg_version_client.cpp sets through
// systemcore_diag_set_package_alert(). It is a standard alert: published on this hub as
// /Netcomm/Alerts/Canary/<level>/page-builder-version.<board id>/{active,text}, so the Driver Station and the page
// builder read it like any other, and kept in this board's own alerts table so the Alerts page shows it. The
// hub does not have to echo a client's own publish back, and a snapshot sweep drops whatever the hub did not
// mention, so the table entry is written directly (and again just before every sweep) rather than waited for.
// The topics live as long as this connection; a new connection publishes them again. The id carries the board's
// own id so two boards on one Systemcore never share (and overwrite) one topic, and the values are stamped in
// the hub's own time base (measured with an NT4 time exchange on this connection), not the board's boot clock.
pkg_alert_t s_pkg_want;
uint64_t s_pkg_active_since;
int s_pkg_local_slot = -1;  // the alerts-table slot of this board's entry, -1 when there is none
int s_pkg_local_level = -1;
char s_board_id[9];  // the last 8 hex digits of the RP2350's unique id

constexpr uint32_t kPkgPubuidBase = 2000;  // + 2 * level + leaf: clear of every subscription uid
constexpr uint32_t kHubClockWaitMs =
    3000;  // publish with the local clock if the hub never answers the ping

static_assert(PKG_ALERT_TEXT_MAX == ALERTS_STR_MAX,
              "the package alert's text must fit the alerts table exactly");

uint32_t pkg_pubuid(int level, pkg_leaf_t leaf) {
  return kPkgPubuidBase + 2u * static_cast<uint32_t>(level) + static_cast<uint32_t>(leaf);
}

const char *board_id() {
  if (s_board_id[0] == '\0') {
    char full[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    pico_get_unique_board_id_string(full, sizeof(full));
    const size_t len = strlen(full);
    snprintf(s_board_id, sizeof(s_board_id), "%s", full + (len > 8 ? len - 8 : 0));
  }
  return s_board_id;
}

bool pkg_local_slot_is_ours(int slot, int level) {
  alerts_entry_t entry;
  char id[PKG_ALERT_ID_MAX];
  return slot >= 0 && pkg_alert_id(id, sizeof(id), board_id()) != 0 &&
         alerts_table_get_at(static_cast<size_t>(slot), &entry) && entry.level == level &&
         strcmp(entry.group, PKG_ALERT_GROUP) == 0 && strcmp(entry.id, id) == 0;
}

err_t pkg_send_publish(int level, pkg_leaf_t leaf) {
  char topic[96];
  char payload[hub_link::kTxBuf];
  if (pkg_alert_topic(topic, sizeof(topic), level, board_id(), leaf) == 0) {
    return ERR_VAL;
  }
  const size_t n =
      pkg_wire_publish(payload, sizeof(payload), topic, leaf == PKG_LEAF_ACTIVE ? "int" : "string",
                       pkg_pubuid(level, leaf));
  return n != 0 ? hub_link::send_text(payload, n) : static_cast<err_t>(ERR_VAL);
}

err_t pkg_send_unpublish(int level, pkg_leaf_t leaf) {
  char payload[hub_link::kTxBuf];
  const size_t n = pkg_wire_unpublish(payload, sizeof(payload), pkg_pubuid(level, leaf));
  return n != 0 ? hub_link::send_text(payload, n) : static_cast<err_t>(ERR_VAL);
}

err_t pkg_send_text_value(int level, const char *text) {
  uint8_t payload[hub_link::kTxBuf];
  const size_t n = pkg_wire_string_value(payload, sizeof(payload), pkg_pubuid(level, PKG_LEAF_TEXT),
                                         pkg_hub_clock_to_server(&s_hub_clock, local_us()), text);
  return n != 0 ? hub_link::send_binary(payload, n) : static_cast<err_t>(ERR_VAL);
}

err_t pkg_send_active_value(int level) {
  uint8_t payload[hub_link::kTxBuf];
  const size_t n =
      pkg_wire_int_value(payload, sizeof(payload), pkg_pubuid(level, PKG_LEAF_ACTIVE),
                         pkg_hub_clock_to_server(&s_hub_clock, local_us()), s_pkg_active_since);
  return n != 0 ? hub_link::send_binary(payload, n) : static_cast<err_t>(ERR_VAL);
}

}  // namespace

void systemcore_diag_pkg_alert_apply_local() {
  if (s_pkg_local_slot >= 0 && (!s_pkg_want.active || s_pkg_local_level != s_pkg_want.level)) {
    // Only this board's own entry, found where it was left: the slot may have been dropped and reused since.
    if (pkg_local_slot_is_ours(s_pkg_local_slot, s_pkg_local_level)) {
      alerts_hub_forget_slot(static_cast<uint8_t>(s_pkg_local_slot));
      alerts_table_remove_at(s_pkg_local_slot);
    }
    s_pkg_local_slot = -1;
    s_pkg_local_level = -1;
  }
  if (!s_pkg_want.active) {
    return;
  }
  char id[PKG_ALERT_ID_MAX];
  if (pkg_alert_id(id, sizeof(id), board_id()) == 0) {
    return;
  }
  const int slot = alerts_table_upsert(PKG_ALERT_GROUP, s_pkg_want.level, id);
  if (slot < 0) {
    return;  // the table is full
  }
  alerts_table_set_text_at(slot, s_pkg_want.text, strlen(s_pkg_want.text));
  alerts_table_set_active_at(slot, s_pkg_active_since);
  if (s_pkg_local_slot != slot) {
    debug_log_trace_linef(
        "[SystemcoreDiag] package alert in the alerts table (level %d, slot %d): %s",
        s_pkg_want.level, slot, s_pkg_want.text);
  }
  s_pkg_local_slot = slot;
  s_pkg_local_level = s_pkg_want.level;
}

// The answer to this client's time ping ([-1, server time, int, local time]) may lead the frame; the
// records after it are the topics' values.
void systemcore_diag_pkg_alert_ingest_binary(const uint8_t *records, size_t records_len) {
  uint64_t server_us, echoed_us;
  size_t used;
  while (pkg_wire_clock_pong(records, records_len, &server_us, &echoed_us, &used)) {
    const bool had_clock = s_hub_clock.have;
    pkg_hub_clock_pong(&s_hub_clock, server_us, echoed_us, local_us());
    if (!had_clock && s_hub_clock.have) {
      debug_log_trace_linef("[SystemcoreDiag] hub clock measured: offset %lld us",
                            static_cast<long long>(s_hub_clock.offset_us));
    }
    records += used;
    records_len -= used;
  }
  if (records_len >= 2 && records[0] == 0x94 && records[1] == 0xFF && !s_hub_clock.have) {
    // A record for topic id -1 that is not a pong this board can read: say what it looked like.
    debug_log_trace_linef(
        "[SystemcoreDiag] unreadable time-sync reply: %02x %02x %02x %02x %02x %02x %02x "
        "%02x",
        records[0], records[1], records_len > 2 ? records[2] : 0, records_len > 3 ? records[3] : 0,
        records_len > 4 ? records[4] : 0, records_len > 5 ? records[5] : 0,
        records_len > 6 ? records[6] : 0, records_len > 7 ? records[7] : 0);
  }
  if (records_len > 0) {
    systemcore_diag_protocol_ingest_binary_frame(records, records_len);
  }
}

// Brings the hub's copy in line with what the package check wants (pkg_hub_plan() decides the steps). Waits for
// the alert snapshot, so what this publishes (and the hub may echo) never lands in the middle of it, and for the
// hub's answer to the time ping, so the values carry the hub's time.
void systemcore_diag_pkg_alert_poll() {
  if (!systemcore_diag_hub_open()) {
    return;
  }
  const uint32_t now = uptime_ms();
  if (!s_hub_clock_ping_sent) {
    uint8_t ping[24];
    const size_t n = pkg_wire_clock_ping(ping, sizeof(ping), local_us());
    const err_t err = n != 0 ? hub_link::send_binary(ping, n) : static_cast<err_t>(ERR_VAL);
    if (err == ERR_MEM) {
      return;  // owed: the next poll pings again
    }
    if (err != ERR_OK) {
      hub_link::close("clock ping send failed");
      return;
    }
    s_hub_clock_ping_sent = true;
    s_hub_clock_ping_at_ms = now;
  }
  if (!hub_alerts::swept() ||
      (!s_hub_clock.have && now - s_hub_clock_ping_at_ms < kHubClockWaitMs)) {
    return;
  }
  // Value frames go through the Robot-contact lock like every other new send
  // (src/robot_contact/robot_contact.h): while the Robot-contact lock is set the plan is simply not
  // carried out, and the next poll after the lock lifts recomputes it from the same want and
  // hub state. The time ping above sits outside this gate on purpose -- measuring the hub's
  // clock sends no values -- and the hub connection keeps its subscribes and pongs while
  // locked, because the alerts the screen shows arrive right through the gate.
  if (!robot_contact::may_contact_robot()) {
    return;
  }
  if (s_pkg_steps_done == 0) {
    pkg_hub_plan(&s_pkg_want, &s_pkg_hub, &s_pkg_plan);
    s_pkg_plan_level = s_pkg_want.level;
  }
  const pkg_hub_plan_t &plan = s_pkg_plan;
  // The plan's sends in order; one the TCP buffer refuses (ERR_MEM) ends this pass and the next poll
  // resumes there, any other failure closes the link.
  err_t err = ERR_OK;
  uint8_t index = 0;
  const auto step = [&](auto send) {
    if (err == ERR_OK && index++ >= s_pkg_steps_done) {
      err = send();
      s_pkg_steps_done += err == ERR_OK;
    }
  };
  const int level = s_pkg_plan_level;
  if (plan.unpublish_old) {
    step([&] { return pkg_send_unpublish(plan.old_level, PKG_LEAF_ACTIVE); });
    step([&] { return pkg_send_unpublish(plan.old_level, PKG_LEAF_TEXT); });
  }
  if (plan.publish) {
    step([&] { return pkg_send_publish(level, PKG_LEAF_ACTIVE); });
    step([&] { return pkg_send_publish(level, PKG_LEAF_TEXT); });
    step([&] { return pkg_send_text_value(level, s_pkg_want.text); });
    step([&] { return pkg_send_active_value(level); });
  } else if (plan.send_text) {
    step([&] { return pkg_send_text_value(s_pkg_hub.declared_level, s_pkg_want.text); });
  }
  if (err == ERR_MEM) {
    return;
  }
  if (err != ERR_OK) {
    hub_link::close("package alert send failed");
    return;
  }
  if (plan.publish) {
    debug_log_trace_linef("[SystemcoreDiag] published the package alert (level %d): %s", level,
                          s_pkg_want.text);
  }
  s_pkg_steps_done = 0;
  pkg_alert_t sent = s_pkg_want;
  sent.level = level;
  pkg_hub_state_after(&plan, &sent, &s_pkg_hub);
  if (s_pkg_text_stale) {
    s_pkg_text_stale = false;
    s_pkg_hub.sent_text[0] = 0;  // the next plan sends the wanted text again
  }
}

// hub_link::close() calls this when the connection dies, forgetting what was declared on it and the clock
// measured on it.
void systemcore_diag_pkg_hub_reset() {
  memset(&s_pkg_hub, 0, sizeof(s_pkg_hub));
  s_pkg_steps_done = 0;
  s_pkg_text_stale = false;
  memset(&s_hub_clock, 0, sizeof(s_hub_clock));
  s_hub_clock_ping_sent = false;
}

void systemcore_diag_set_package_alert(bool active, int level, const char *text) {
  const char *const wanted_text = active && text != nullptr ? text : "";
  const bool same =
      active == s_pkg_want.active &&
      (!active || (level == s_pkg_want.level && strcmp(wanted_text, s_pkg_want.text) == 0));
  if (same) {
    return;
  }
  if (active && (!s_pkg_want.active || level != s_pkg_want.level)) {
    s_pkg_active_since = local_us() | 1;  // "active since": it changed now
  }
  s_pkg_text_stale |= s_pkg_steps_done > 0;
  s_pkg_want.active = active;
  s_pkg_want.level = level;
  snprintf(s_pkg_want.text, sizeof(s_pkg_want.text), "%s", wanted_text);
  systemcore_diag_pkg_alert_apply_local();
}
