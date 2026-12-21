#pragma once

#include <cstddef>
#include <cstdint>

#include "log_store/log_store.h"

// Where a saved support bundle goes: the MicroSD card when a usable one is in the slot (it then holds ALL
// persistent logs), the internal flash store otherwise. log_fetch.cpp and the System menu talk to this,
// never to the two stores directly. The calls mirror log_store.h; a record in progress stays with the store
// it began on, whatever happens to the card meanwhile.
//
// Only the AMOLED164 build has a card slot (CANARY_HAS_SD); everywhere else this is the flash store.

// The card, probed at boot after log_store_init() and the export-mode check, before USB (bounded, and covered by
// the boot-loop guard). A no-op without a slot.
void log_sink_init_card();
// Looks for a card that was inserted after boot. Cheap when one is already mounted; call it when the user
// starts something that needs to know (a save, the System menu opening), never from a poll.
void log_sink_refresh();

bool log_sink_on_sd();
// There is somewhere to save to.
bool log_sink_enabled();
// Bundles saved in the store that new ones go to.
size_t log_sink_count();
uint32_t log_sink_free_kb();

LogStoreBegin log_sink_begin(const char *name, uint32_t payload_len);
bool log_sink_prepare_step();
bool log_sink_write(const uint8_t *data, size_t len);
bool log_sink_commit();
void log_sink_abort();
bool log_sink_busy();
bool log_sink_failed();
