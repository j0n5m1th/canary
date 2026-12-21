#include "alerts/alerts_hub.h"

#include <string.h>

#include "alerts/alerts_table.h"

// Two topics (active, text) per alert.
#define ALERTS_HUB_MAX_TOPICS (ALERTS_MAX_ENTRIES * 2)

typedef struct {
  bool in_use;
  uint8_t slot;  // the alerts table slot of this topic's alert
  alerts_hub_leaf_t leaf;
  uint32_t id;  // the hub's topic id
} topic_t;

static topic_t s_topics[ALERTS_HUB_MAX_TOPICS];

void alerts_hub_reset(void) {
  memset(s_topics, 0, sizeof(s_topics));
}

static bool ends_with(const char *s, size_t len, const char *suffix) {
  const size_t suffix_len = strlen(suffix);
  return len >= suffix_len && memcmp(s + len - suffix_len, suffix, suffix_len) == 0;
}

bool alerts_hub_parse_name(const char *name, char *group, size_t group_size, int *level, char *id,
                           size_t id_size, alerts_hub_leaf_t *leaf) {
  if (name == NULL || group == NULL || level == NULL || id == NULL || leaf == NULL ||
      group_size == 0 || id_size == 0) {
    return false;
  }
  // The hub's names carry the leading slash; tolerate a name without it, as the rest of the hub
  // client does.
  const char *prefix = ALERTS_HUB_PREFIX;
  if (name[0] != '/') {
    ++prefix;
  }
  const size_t prefix_len = strlen(prefix);
  if (strncmp(name, prefix, prefix_len) != 0) {
    return false;
  }
  const char *rest = name + prefix_len;
  size_t rest_len = strlen(rest);

  if (ends_with(rest, rest_len, "/active")) {
    *leaf = ALERTS_HUB_LEAF_ACTIVE;
    rest_len -= strlen("/active");
  } else if (ends_with(rest, rest_len, "/text")) {
    *leaf = ALERTS_HUB_LEAF_TEXT;
    rest_len -= strlen("/text");
  } else {
    return false;
  }

  // <group>/<level>/<id>: the group has no '/', the level is digits, and the id is everything after
  // (it may hold spaces, quotes and parentheses: "Pigeon 2 0 (\"can_s2\") FirmVersCheck").
  const char *group_end = memchr(rest, '/', rest_len);
  if (group_end == NULL || group_end == rest) {
    return false;
  }
  const char *level_start = group_end + 1;
  const char *rest_end = rest + rest_len;
  const char *level_end = memchr(level_start, '/', (size_t)(rest_end - level_start));
  if (level_end == NULL || level_end == level_start) {
    return false;
  }
  int parsed_level = 0;
  for (const char *c = level_start; c < level_end; ++c) {
    if (*c < '0' || *c > '9' || parsed_level > 1000) {
      return false;
    }
    parsed_level = parsed_level * 10 + (*c - '0');
  }
  const char *id_start = level_end + 1;
  if (id_start >= rest_end) {
    return false;
  }

  const size_t group_len = (size_t)(group_end - rest);
  const size_t id_len = (size_t)(rest_end - id_start);
  const size_t group_copy = group_len < group_size - 1 ? group_len : group_size - 1;
  const size_t id_copy = id_len < id_size - 1 ? id_len : id_size - 1;
  memcpy(group, rest, group_copy);
  group[group_copy] = '\0';
  memcpy(id, id_start, id_copy);
  id[id_copy] = '\0';
  *level = parsed_level;
  return true;
}

static topic_t *find_topic(uint32_t id) {
  for (size_t i = 0; i < ALERTS_HUB_MAX_TOPICS; ++i) {
    if (s_topics[i].in_use && s_topics[i].id == id) {
      return &s_topics[i];
    }
  }
  return NULL;
}

bool alerts_hub_announce(uint32_t id, const char *name) {
  char group[ALERTS_STR_MAX];
  char alert_id[ALERTS_STR_MAX];
  int level;
  alerts_hub_leaf_t leaf;
  if (!alerts_hub_parse_name(name, group, sizeof(group), &level, alert_id, sizeof(alert_id),
                             &leaf)) {
    return false;
  }
  const int slot = alerts_table_upsert(group, level, alert_id);
  if (slot < 0) {
    return true;  // an alert topic, but the table is full: dropped
  }
  topic_t *topic = find_topic(id);
  if (topic == NULL) {
    for (size_t i = 0; i < ALERTS_HUB_MAX_TOPICS; ++i) {
      if (!s_topics[i].in_use) {
        topic = &s_topics[i];
        break;
      }
    }
  }
  if (topic == NULL) {
    return true;
  }
  topic->in_use = true;
  topic->id = id;
  topic->slot = (uint8_t)slot;
  topic->leaf = leaf;
  return true;
}

void alerts_hub_unannounce(uint32_t id) {
  const topic_t *topic = find_topic(id);
  if (topic == NULL) {
    return;
  }
  const uint8_t slot = topic->slot;
  alerts_table_remove_at(slot);
  for (size_t i = 0; i < ALERTS_HUB_MAX_TOPICS; ++i) {
    if (s_topics[i].in_use && s_topics[i].slot == slot) {
      memset(&s_topics[i], 0, sizeof(s_topics[i]));
    }
  }
}

void alerts_hub_forget_slot(uint8_t slot) {
  for (size_t i = 0; i < ALERTS_HUB_MAX_TOPICS; ++i) {
    if (s_topics[i].in_use && s_topics[i].slot == slot) {
      memset(&s_topics[i], 0, sizeof(s_topics[i]));
    }
  }
}

bool alerts_hub_has_id(uint32_t id) {
  return find_topic(id) != NULL;
}

void alerts_hub_set_active(uint32_t id, int64_t value) {
  const topic_t *topic = find_topic(id);
  if (topic == NULL || topic->leaf != ALERTS_HUB_LEAF_ACTIVE) {
    return;
  }
  alerts_table_set_active_at(topic->slot, value > 0 ? (uint64_t)value : 0);
}

void alerts_hub_set_text(uint32_t id, const char *text, size_t len) {
  const topic_t *topic = find_topic(id);
  if (topic == NULL || topic->leaf != ALERTS_HUB_LEAF_TEXT) {
    return;
  }
  alerts_table_set_text_at(topic->slot, text, len);
}
