// Looking for another Board's topics by name (nt4_watch_devices() asks the server for them), shared
// by the lone-board test (nt4_solo.c) and the save turns (log_store/log_turn.cpp).
#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// `leaf` is another Board's topic name after its Device ID ("/Status/..." and on); `order` is that ID
// against ours, as strncmp() gives it (never 0).
typedef bool (*nt4_peer_match_t)(const char *leaf, int order);

// Whether a topic of another Board that `match` accepts is announced in this session. Names kept
// from before a reconnect are forgotten on the way. Flash-resident cold code.
bool nt4_peer_topic_present(nt4_peer_match_t match);

#ifdef __cplusplus
}
#endif
