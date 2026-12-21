#pragma once

#include <cstddef>
#include <cstdint>

// The package alert on the Hub (systemcore_diag_pkg_alert.cpp, flash-resident): what the page builder
// package check found, kept in this Board's alert table and published on the Hub as a standard alert,
// with the hub time base its values are stamped with. The setter, systemcore_diag_set_package_alert(), is
// the public interface (systemcore_diag_client.h); these are what the Hub client calls.

// The package alert's hub state (what this connection has declared, and the hub clock measured on it)
// dies with the connection: hub_link::close() calls this so the next connection publishes the topics
// again, and measures the hub's clock again.
void systemcore_diag_pkg_hub_reset();

// The alerts snapshot is about to close: write this Board's own package alert into the alert table, so it
// survives the sweep that drops everything the hub did not mention.
void systemcore_diag_pkg_alert_apply_local();

// A binary message arrived on the Hub: leading time-sync pongs (answers to this publisher's own ping) are
// folded into the hub clock, and the records after them are the hub topics' values.
void systemcore_diag_pkg_alert_ingest_binary(const uint8_t *records, size_t records_len);

// One poll of the publisher (from the Hub client's cold poll): sends the time ping, then brings the hub's
// copy of the package alert in line with what is wanted.
void systemcore_diag_pkg_alert_poll();
