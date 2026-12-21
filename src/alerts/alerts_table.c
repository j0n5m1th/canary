#include "alerts/alerts_table.h"

#include <string.h>

#include "alerts/alerts_protocol.h"
#include "cstr_copy.h"

typedef struct {
  bool in_use;
  uint64_t index;  // The wire index currently bound to this slot.
  // Which snapshot last mentioned this slot -- see
  // alerts_table_end_snapshot(), which evicts anything left behind.
  uint32_t generation;
  alerts_entry_t entry;
} alerts_slot_t;

static alerts_slot_t s_slots[ALERTS_MAX_ENTRIES];
static uint32_t s_generation = 0;

void alerts_table_reset(void) {
  memset(s_slots, 0, sizeof(s_slots));
  s_generation = 0;
}

void alerts_table_begin_snapshot(void) {
  ++s_generation;
}

void alerts_table_end_snapshot(void) {
  for (size_t i = 0; i < ALERTS_MAX_ENTRIES; ++i) {
    if (s_slots[i].in_use && s_slots[i].generation != s_generation) {
      memset(&s_slots[i], 0, sizeof(s_slots[i]));
    }
  }
}

static alerts_slot_t *find_or_create(uint64_t index) {
  for (size_t i = 0; i < ALERTS_MAX_ENTRIES; ++i) {
    if (s_slots[i].in_use && s_slots[i].index == index) {
      return &s_slots[i];
    }
  }
  for (size_t i = 0; i < ALERTS_MAX_ENTRIES; ++i) {
    if (!s_slots[i].in_use) {
      memset(&s_slots[i], 0, sizeof(s_slots[i]));
      s_slots[i].in_use = true;
      s_slots[i].index = index;
      s_slots[i].entry.level = -1;
      s_slots[i].generation = s_generation;
      return &s_slots[i];
    }
  }
  return NULL;  // Table full -- caller drops this update.
}

void alerts_table_apply(uint8_t type, uint64_t index, const uint8_t *payload, size_t payload_len) {
  alerts_slot_t *slot = find_or_create(index);
  if (slot == NULL) {
    return;
  }
  // Stamped on every message, not just PATH: an alert whose declaration
  // arrived in an earlier snapshot is still very much present if this one
  // only re-sends its ACTIVE state.
  slot->generation = s_generation;

  switch (type) {
    case ALERTS_MSG_PATH: {
      char group[ALERTS_STR_MAX];
      char id[ALERTS_STR_MAX];
      int level = ALERTS_LEVEL_UNKNOWN;
      if (alerts_protocol_parse_path((const char *)payload, payload_len, group, sizeof(group),
                                     &level, id, sizeof(id))) {
        cstr_copy(slot->entry.group, sizeof(slot->entry.group), group);
        cstr_copy(slot->entry.id, sizeof(slot->entry.id), id);
        slot->entry.level = level;
      }
      break;
    }
    case ALERTS_MSG_TEXT:
      cstr_copy_n(slot->entry.text, sizeof(slot->entry.text), (const char *)payload, payload_len);
      break;
    case ALERTS_MSG_ACTIVE: {
      if (payload_len < 8) {
        break;  // Malformed -- ignore rather than read past the buffer.
      }
      uint64_t value = 0;
      for (int i = 0; i < 8; ++i) {
        value = (value << 8) | (uint64_t)payload[i];
      }
      slot->entry.active_since = value;
      slot->entry.active = value != 0;
      break;
    }
    default:
      break;  // Caller bug (see this function's doc comment) -- ignore.
  }
}

// ---- Hub-fed entries: addressed by (group, level, id), reported as slot numbers ----------------------

static bool slot_valid(int slot) {
  return slot >= 0 && slot < ALERTS_MAX_ENTRIES && s_slots[slot].in_use;
}

int alerts_table_upsert(const char *group, int level, const char *id) {
  if (group == NULL || id == NULL) {
    return -1;
  }
  char group_key[ALERTS_STR_MAX];
  char id_key[ALERTS_STR_MAX];
  cstr_copy_n(group_key, sizeof(group_key), group, strlen(group));
  cstr_copy_n(id_key, sizeof(id_key), id, strlen(id));

  int free_slot = -1;
  for (int i = 0; i < ALERTS_MAX_ENTRIES; ++i) {
    if (!s_slots[i].in_use) {
      if (free_slot < 0) {
        free_slot = i;
      }
      continue;
    }
    if (s_slots[i].entry.level == level && strcmp(s_slots[i].entry.group, group_key) == 0 &&
        strcmp(s_slots[i].entry.id, id_key) == 0) {
      s_slots[i].generation = s_generation;
      return i;
    }
  }
  if (free_slot < 0) {
    return -1;  // Table full: the alert is dropped, as alerts_table_apply() does.
  }
  alerts_slot_t *slot = &s_slots[free_slot];
  memset(slot, 0, sizeof(*slot));
  slot->in_use = true;
  slot->index = UINT64_MAX - (uint64_t)free_slot;  // never a wire index
  slot->generation = s_generation;
  memcpy(slot->entry.group, group_key, sizeof(slot->entry.group));
  memcpy(slot->entry.id, id_key, sizeof(slot->entry.id));
  slot->entry.level = level;
  return free_slot;
}

void alerts_table_set_active_at(int slot, uint64_t active_since) {
  if (!slot_valid(slot)) {
    return;
  }
  s_slots[slot].generation = s_generation;
  s_slots[slot].entry.active_since = active_since;
  s_slots[slot].entry.active = active_since != 0;
}

void alerts_table_set_text_at(int slot, const char *text, size_t len) {
  if (!slot_valid(slot) || text == NULL) {
    return;
  }
  s_slots[slot].generation = s_generation;
  cstr_copy_n(s_slots[slot].entry.text, sizeof(s_slots[slot].entry.text), text, len);
}

void alerts_table_remove_at(int slot) {
  if (slot_valid(slot)) {
    memset(&s_slots[slot], 0, sizeof(s_slots[slot]));
  }
}

size_t alerts_table_count(void) {
  size_t count = 0;
  for (size_t i = 0; i < ALERTS_MAX_ENTRIES; ++i) {
    if (s_slots[i].in_use) {
      ++count;
    }
  }
  return count;
}

size_t alerts_table_active_count(void) {
  size_t count = 0;
  for (size_t i = 0; i < ALERTS_MAX_ENTRIES; ++i) {
    if (s_slots[i].in_use && s_slots[i].entry.active) {
      ++count;
    }
  }
  return count;
}

// True for the levels this project knows how to rank; everything else is
// deferred to the trailing pass below.
static bool is_known_level(int level) {
  return level >= ALERTS_LEVEL_HIGH && level <= ALERTS_LEVEL_LOW;
}

size_t alerts_table_select_active_borrowed(const alerts_entry_t **out, size_t max) {
  if (out == NULL || max == 0) {
    return 0;
  }

  size_t count = 0;
  for (int want_level = 0; want_level <= 2 && count < max; ++want_level) {
    for (size_t i = 0; i < ALERTS_MAX_ENTRIES && count < max; ++i) {
      if (s_slots[i].in_use && s_slots[i].entry.active && s_slots[i].entry.level == want_level) {
        out[count++] = &s_slots[i].entry;
      }
    }
  }

  // Anything active whose level this client doesn't recognize still shows,
  // just after everything it does.
  for (size_t i = 0; i < ALERTS_MAX_ENTRIES && count < max; ++i) {
    if (s_slots[i].in_use && s_slots[i].entry.active && !is_known_level(s_slots[i].entry.level)) {
      out[count++] = &s_slots[i].entry;
    }
  }

  return count;
}

size_t alerts_table_select_active(alerts_entry_t *out, size_t max) {
  if (out == NULL || max == 0) {
    return 0;
  }

  // One traversal, shared with the borrowed shape production uses: whatever
  // ordering rule the page shows is exactly what this copies out.
  const alerts_entry_t *ptrs[ALERTS_MAX_ENTRIES];
  const size_t count = alerts_table_select_active_borrowed(ptrs, max);
  for (size_t i = 0; i < count; ++i) {
    out[i] = *ptrs[i];
  }
  return count;
}

bool alerts_table_get_at(size_t slot_index, alerts_entry_t *out) {
  if (out == NULL) {
    return false;
  }
  size_t seen = 0;
  for (size_t i = 0; i < ALERTS_MAX_ENTRIES; ++i) {
    if (!s_slots[i].in_use) {
      continue;
    }
    if (seen == slot_index) {
      *out = s_slots[i].entry;
      return true;
    }
    ++seen;
  }
  return false;
}
