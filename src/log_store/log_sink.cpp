#include "log_store/log_sink.h"

#if defined(CANARY_HAS_SD) && CANARY_HAS_SD
#define LOG_SINK_SD 1
#include "log_store/sd_store.h"
#else
#define LOG_SINK_SD 0
#endif

namespace {

#if LOG_SINK_SD
bool s_record_on_sd = false;  // the record in progress (log_sink_begin chose it)
#endif

}  // namespace

void log_sink_init_card() {
#if LOG_SINK_SD
  sd_store_init();
#endif
}

void log_sink_refresh() {
#if LOG_SINK_SD
  sd_store_refresh();
#endif
}

bool log_sink_on_sd() {
#if LOG_SINK_SD
  return sd_store_present();
#else
  return false;
#endif
}

bool log_sink_enabled() {
  return log_sink_on_sd() || log_store_enabled();
}

size_t log_sink_count() {
#if LOG_SINK_SD
  if (sd_store_present()) {
    return sd_store_count();
  }
#endif
  return log_store_count();
}

uint32_t log_sink_free_kb() {
#if LOG_SINK_SD
  if (sd_store_present()) {
    return static_cast<uint32_t>(sd_store_free_bytes() / 1024u);
  }
#endif
  return log_store_free_bytes() / 1024u;
}

LogStoreBegin log_sink_begin(const char *name, uint32_t payload_len) {
#if LOG_SINK_SD
  if (sd_store_present()) {
    const LogStoreBegin r = sd_store_begin(name, payload_len);
    s_record_on_sd = r == LogStoreBegin::kOk;
    return r;
  }
  s_record_on_sd = false;
#endif
  return log_store_begin(name, payload_len);
}

bool log_sink_prepare_step() {
#if LOG_SINK_SD
  if (s_record_on_sd) {
    return sd_store_prepare_step();
  }
#endif
  return log_store_prepare_step();
}

bool log_sink_write(const uint8_t *data, size_t len) {
#if LOG_SINK_SD
  if (s_record_on_sd) {
    return sd_store_write(data, len);
  }
#endif
  return log_store_write(data, len);
}

bool log_sink_commit() {
#if LOG_SINK_SD
  if (s_record_on_sd) {
    const bool ok = sd_store_commit();
    s_record_on_sd = !ok && sd_store_busy();
    return ok;
  }
#endif
  return log_store_commit();
}

void log_sink_abort() {
#if LOG_SINK_SD
  if (s_record_on_sd) {
    sd_store_abort();
    s_record_on_sd = false;
    return;
  }
#endif
  log_store_abort();
}

bool log_sink_busy() {
#if LOG_SINK_SD
  if (s_record_on_sd) {
    return sd_store_busy();
  }
#endif
  return log_store_busy();
}

bool log_sink_failed() {
#if LOG_SINK_SD
  if (s_record_on_sd) {
    return sd_store_failed();
  }
#endif
  return log_store_failed();
}
