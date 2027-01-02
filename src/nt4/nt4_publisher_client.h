#pragma once

// The application's side of publishing: topics it publishes on its own account, under its own
// pubuids, beside the pool the widgets publish from (nt4/nt4_publish.h). The application registers
// one set of callbacks; the publishers call them as the connection opens, drops and is polled, and
// the application declares and sends through the functions below. src/nt4 knows none of its topics.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "nt4/nt4_publisher_declare.h"

// The application's pubuids are [NT4_CLIENT_PUBUID_FIRST, NT4_DYNAMIC_PUBLISHER_PUBUID_BASE); the
// pool's follow. All stay below 128: a pubuid is written as a msgpack positive fixint.
#define NT4_CLIENT_PUBUID_FIRST 100u
#define NT4_DYNAMIC_PUBLISHER_PUBUID_BASE 111u

#ifdef __cplusplus
extern "C" {
#endif

// Any callback may be NULL. All run on the main loop.
typedef struct {
  // A new session: nothing is declared on it, and no subscription from nt4_subscribe_names() holds.
  void (*session_opened)(void);
  void (*session_closed)(void);  // once for each session that opened
  // Put the owed declarations (and withdrawals) on the wire. True if one must be tried again: it is
  // asked again after the retry delay. Runs before the pool's own declarations.
  bool (*declare)(void);
  // Send the owed values. True while some are still owed: the client is then polled again on the
  // next pass, and otherwise only after nt4_publisher_wake() or a declaration.
  bool (*poll)(void);
  // A debug_log_line() message; false if it did not go out.
  bool (*debug_log)(const char *message);
} nt4_publisher_client_t;

// Registers the callbacks (NULL removes them), before the first session opens. The struct must
// outlive the registration.
void nt4_publisher_client_set(const nt4_publisher_client_t *client);

// The client has a declaration or withdrawal to make: declare() is called now if the session is
// open, or when one is.
void nt4_publisher_owe(void);
// The client has a value to send: poll() is called on the next pass.
void nt4_publisher_wake(void);

// Declares `name` as published under `pubuid` with the NT4 type name `type`. For declare(). Fails,
// sending nothing, if either is empty or has a quote, backslash or control byte, or if the message
// would not fit.
nt4_pub_result_t nt4_publisher_declare(const char *name, uint32_t pubuid, const char *type);
// Withdraws `pubuid`. For declare().
nt4_pub_result_t nt4_publisher_undeclare(uint32_t pubuid);

// Writes one value, msgpack-encoded, into out[0, cap) and its NT4 type code into *nt4_type; returns
// its length, or 0 for nothing to send (absent, or too long).
typedef size_t (*nt4_value_writer_t)(uint8_t *out, size_t cap, const void *ctx, uint8_t *nt4_type);

typedef enum { NT4_RECORD_SENT, NT4_RECORD_NOTHING, NT4_RECORD_FAILED } nt4_record_result_t;

// Sends a value, stamped with the clock-synced time, on a publisher already declared.
nt4_record_result_t nt4_publisher_send(uint32_t pubuid, nt4_value_writer_t write_value,
                                       const void *ctx);
// The same for a string of at most NT4_STRING_PUBLISH_MAX bytes. False if it did not go out. The
// pool's publishers (nt4/nt4_publish.h) do not wait for the client's declarations.
bool nt4_publisher_send_string(uint32_t pubuid, const char *value);

// Asks the server to announce every topic under `prefixes`, without values, as subscription
// `subuid` (one the subscription set does not use). False if it was not asked: not connected, the
// send did not fit, or a prefix is one nt4_publisher_declare() would refuse as a name.
bool nt4_subscribe_names(uint32_t subuid, const char *const *prefixes, size_t count);

#ifdef __cplusplus
}
#endif
