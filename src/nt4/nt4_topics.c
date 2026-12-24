#include "nt4_topics.h"

#include <stdio.h>
#include <string.h>

#include "debug_log.h"

typedef struct {
  uint32_t id;
  uint32_t name_hash;  // hash_name(name) -- see find_by_name().
  char name[NT4_TOPIC_NAME_MAX];
  char type[NT4_TOPIC_TYPE_MAX];
  bool valid;
  bool pinned;          // Created by nt4_topics_set_*_local(): never evicted by an unannounce.
  uint32_t generation;  // s_generation when the value was last stored (see
                        // nt4_topics_generation_ref()).
  nt4_value_type_t value_type;
  size_t raw_len;            // Valid only when value_type == NT4_VALUE_RAW: how
                             // many bytes of value.raw are in use (raw data isn't
                             // self-delimiting/NUL-terminated like a string).
  int8_t string_array_slot;  // Valid only when value_type ==
                             // NT4_VALUE_STRING_ARRAY: index into
                             // s_string_array_pool[], or -1 if this topic
                             // has never held one. See that pool's own
                             // comment for why string[] values live
                             // there instead of in value.raw below.
  union {
    bool b;
    double d;
    int64_t i;
    char s[NT4_STRING_VALUE_MAX];
    uint8_t raw[NT4_STRING_VALUE_MAX];
  } value;
#if NT4_TOPIC_AGE_TRACKING
  uint32_t updated_ms;           // See nt4_topics_get_updated_ms()'s doc comment.
  uint64_t source_timestamp_us;  // See nt4_topics_get_source_timestamp_us().
  bool has_source_timestamp;
#endif
} nt4_topic_t;

static nt4_topic_t s_topics[NT4_MAX_TOPICS];
static size_t s_topic_count;

// Rate limit for nt4_topics_set_raw()'s hex dump (see NT4_RAW_DUMP_INTERVAL_MS):
// per raw topic, whether it has been dumped, when it last was, and how many raw
// values it has received since. A small table instead of three fields in every
// topic slot: only a handful of topics are ever raw (the ControlWord and the
// struct topics), and the per-slot fields cost 4 KB of SRAM across the table. Keyed
// by the NT4 topic id, not the slot, because unannouncing a topic compacts the
// table and moves slots. When the table is full a further raw topic is simply not
// dumped (its values are still stored), so a flood of raw topics can never become a
// flood of log lines.
typedef struct {
  bool used;
  bool dumped;
  uint32_t id;
  uint32_t last_ms;
  uint32_t updates_since_dump;
} raw_dump_state_t;
static raw_dump_state_t s_raw_dump[NT4_RAW_DUMP_TRACKED];

// The state for `id`, claiming a free entry the first time it is seen; NULL when
// all entries belong to other topics.
static raw_dump_state_t *raw_dump_state_for(uint32_t id) {
  raw_dump_state_t *free_entry = NULL;
  for (size_t i = 0; i < NT4_RAW_DUMP_TRACKED; ++i) {
    if (s_raw_dump[i].used) {
      if (s_raw_dump[i].id == id)
        return &s_raw_dump[i];
    } else if (free_entry == NULL) {
      free_entry = &s_raw_dump[i];
    }
  }
  if (free_entry != NULL) {
    memset(free_entry, 0, sizeof(*free_entry));
    free_entry->used = true;
    free_entry->id = id;
  }
  return free_entry;
}

// Side storage for NT4_VALUE_STRING_ARRAY values -- see
// NT4_STRING_ARRAY_VALUE_MAX's comment (nt4_topics.h) for why this is a
// separate small pool rather than every topic slot's own value.raw:
// string[] is rare (camera discovery today) and its realistic size (a
// captured real "streams" value needed ~254 bytes across 8 elements) is
// far bigger than the 128-byte budget every one of NT4_MAX_TOPICS shares
// for bool/double/int/string/raw.
// Two entry classes -- see NT4_STRING_ARRAY_SMALL_SLOTS in the header. Slot i < SMALL
// is a 384-byte entry, the rest are 512-byte; the metadata is per slot.
typedef struct {
  bool used;
  uint8_t element_count;
  uint16_t packed_len;
} nt4_string_array_entry_t;
static nt4_string_array_entry_t s_string_array_pool[NT4_STRING_ARRAY_POOL_SIZE];
static uint8_t s_string_array_small[NT4_STRING_ARRAY_SMALL_SLOTS][NT4_STRING_ARRAY_VALUE_MAX];
static uint8_t s_string_array_large[NT4_STRING_ARRAY_LARGE_SLOTS][NT4_STRING_ARRAY_ENTRY_MAX];

static uint8_t *string_array_data(int slot) {
  return slot < NT4_STRING_ARRAY_SMALL_SLOTS
             ? s_string_array_small[slot]
             : s_string_array_large[slot - NT4_STRING_ARRAY_SMALL_SLOTS];
}
static bool s_string_array_pool_full_logged;

// Bumped only when a NEW topic enters the table or an existing one changes
// type (see nt4_topics_revision() in the header). A caller that re-scans
// the table every poll (camera/camera_pages.cpp) uses this to skip scans
// that provably can't find anything new.
static uint32_t s_revision;

// Open-addressing hash indexes over s_topics[], one keyed by name and one
// by server id, each holding (slot index + 1), 0 = empty, linear probing.
// Linear scans are too slow here: on the board a scan of a
// ~170-topic table costs ~10us (~8 cycles/entry at 150MHz) -- measured with
// the main-loop profiler (CANARY_LOOP_PROFILE in diagnostics/loop_profile.h). Two
// callers do a by-name lookup every main-loop iteration
// (page_manager_poll()'s ActivePage read, bootsel_trigger_poll()), which
// alone cut the connected main loop from ~54k to ~21k iterations/s, and
// every incoming value record did two by-id scans. Sized at 2x
// NT4_MAX_TOPICS so the load factor never exceeds 0.5.
#define NT4_TOPIC_INDEX_SIZE 256
_Static_assert((NT4_TOPIC_INDEX_SIZE & (NT4_TOPIC_INDEX_SIZE - 1)) == 0,
               "index size must be a power of two");
_Static_assert(NT4_TOPIC_INDEX_SIZE >= 2 * NT4_MAX_TOPICS, "index load factor must stay <= 0.5");
_Static_assert(NT4_MAX_TOPICS < UINT16_MAX, "slot index + 1 must fit in uint16_t");
#define NT4_TOPIC_INDEX_MASK (NT4_TOPIC_INDEX_SIZE - 1)

static uint16_t s_name_index[NT4_TOPIC_INDEX_SIZE];
static uint16_t s_id_index[NT4_TOPIC_INDEX_SIZE];
// Set when some existing topic's id changes (a re-announce under a new id,
// i.e. every reconnect) or a topic is evicted: the id index is rebuilt from
// scratch on the next find_by_id() rather than supporting deletion.
static bool s_id_index_dirty;
// Set when a topic is evicted (see nt4_topics_unannounce()): the name index is
// rebuilt on the next find_by_name(). Lazy, so a burst of unannounces costs
// one rebuild. While set, new topics are not inserted (the rebuild will).
static bool s_name_index_dirty;

// Bumped by nt4_topics_reset() AND by every eviction (nt4_topics_unannounce(),
// which compacts the table, so slots move): invalidates every nt4_topic_ref_t
// (see resolve_ref()), whose cached slot would otherwise outlive the topic
// that was in it. Starts at 1 so a zero-initialized ref never looks current.
static uint32_t s_epoch = 1;

// Stamped onto a topic each time its value is stored (see
// nt4_topics_generation_ref()). Table-wide and never reset, so a stamp
// taken before nt4_topics_reset() can't match one given out after it.
static uint32_t s_generation = 0;

static void stamp_generation(nt4_topic_t *topic) {
  if (++s_generation == 0) {
    s_generation = 1;  // 0 means "no value" to callers
  }
  topic->generation = s_generation;
}

static nt4_topics_clock_t s_clock = NULL;

// Time from the injected clock. Unset -> 0 is the documented fallback
// (nt4_topics.h): the raw-dump rate limit never elapses (only the first
// value dumps) and age tracking stamps 0, which means "never" everywhere
// else in this file. boot_sequence.cpp installs the clock before any of
// this can run; tests inject their own or leave it unset deliberately.
static uint32_t now_ms(void) {
  return s_clock != NULL ? s_clock() : 0;
}

#if NT4_TOPIC_AGE_TRACKING
static void stamp_updated(nt4_topic_t *topic) {
  topic->updated_ms = now_ms();
}
#endif

// The whole "value freshly stored" protocol, whatever the type: every setter
// calls this after writing its payload, so a change to what a stored value
// means (valid, generation, age) lands here once. The per-setter trace line
// stays at the call site -- the payload format differs per type.
static void mark_value_stored(nt4_topic_t *topic, nt4_value_type_t type) {
  topic->value_type = type;
  topic->valid = true;
  stamp_generation(topic);
#if NT4_TOPIC_AGE_TRACKING
  stamp_updated(topic);
#endif
}

// The shared string store: bounds check, copy, NUL. False if the value does
// not fit -- nothing is written then. Callers stamp and trace on success.
static bool store_string_value(nt4_topic_t *topic, const char *value, size_t value_len) {
  if (value_len >= sizeof(topic->value.s)) {
    return false;
  }
  memcpy(topic->value.s, value, value_len);
  topic->value.s[value_len] = '\0';
  return true;
}

void nt4_topics_set_clock(nt4_topics_clock_t clock_fn) {
  s_clock = clock_fn;
}

// Whether nt4_topics_announce() has already reported a full table, and how
// many announces it has dropped (see nt4_topics_dropped_announces()).
static bool s_reported_table_full = false;
static uint32_t s_dropped_announces = 0;

void nt4_topics_reset(void) {
  s_reported_table_full = false;
  s_dropped_announces = 0;
  // memset, not just s_topic_count = 0: a slot's stale valid/value_type
  // from a previous topic that used to occupy it must not leak into
  // whatever topic reuses that slot index next -- otherwise a freshly
  // re-announced topic can appear to already have a value it was never
  // actually given (only ever observable in tests, since this table is
  // zero-initialized static storage in real firmware and this function is
  // only ever called once more there, at one-time init).
  memset(s_topics, 0, sizeof(s_topics));
  memset(s_raw_dump, 0, sizeof(s_raw_dump));
  memset(s_name_index, 0, sizeof(s_name_index));
  memset(s_id_index, 0, sizeof(s_id_index));
  memset(s_string_array_pool, 0, sizeof(s_string_array_pool));
  memset(s_string_array_small, 0, sizeof(s_string_array_small));
  memset(s_string_array_large, 0, sizeof(s_string_array_large));
  s_string_array_pool_full_logged = false;
  s_id_index_dirty = false;
  s_name_index_dirty = false;
  s_topic_count = 0;
  s_revision = 0;
  ++s_epoch;
}

uint32_t nt4_topics_dropped_announces(void) {
  return s_dropped_announces;
}

size_t nt4_topics_count(void) {
  return s_topic_count;
}

uint32_t nt4_topics_revision(void) {
  return s_revision;
}

bool nt4_topics_get_name_at(size_t index, char *out, size_t out_size) {
  if (index >= s_topic_count || out == NULL || out_size == 0) {
    return false;
  }
  const size_t length = strlen(s_topics[index].name);
  if (length >= out_size) {
    return false;
  }
  memcpy(out, s_topics[index].name, length + 1);
  return true;
}

const char *nt4_topics_name_at(size_t index) {
  // Zero-copy sibling of nt4_topics_get_name_at(): hands back a pointer
  // directly into the table's own static storage instead of memcpy-ing the
  // name out. Valid until the next nt4_topics_reset() or eviction
  // (nt4_topics_unannounce(), which moves the last topic into the freed
  // slot); announces only ever append and find_by_name() matches in place,
  // so a caller enumerating the whole table in one pass (camera/camera_pages.cpp) can read each
  // name through this pointer with no copy at all.
  if (index >= s_topic_count) {
    return NULL;
  }
  return s_topics[index].name;
}

// A topic name and a lookup name are considered equal if they match
// exactly, or match after stripping one leading '/' from whichever side
// has it -- the server is consistent about the leading slash, but callers
// (constants in src/main.cpp) may or may not include it.
static bool names_equal(const char *a, const char *b) {
  if (strcmp(a, b) == 0) {
    return true;
  }
  const char *a_norm = a[0] == '/' ? a + 1 : a;
  const char *b_norm = b[0] == '/' ? b + 1 : b;
  return strcmp(a_norm, b_norm) == 0;
}

// FNV-1a over the name with one leading '/' stripped -- i.e. over exactly
// the part names_equal() ultimately compares, so two names names_equal()
// considers equal always hash equal (an exact match strips the same slash
// from both sides; the normalized match compares these very bytes).
static uint32_t hash_name(const char *name) {
  const char *p = name[0] == '/' ? name + 1 : name;
  uint32_t h = 2166136261u;
  for (; *p != '\0'; ++p) {
    h = (h ^ (uint8_t)*p) * 16777619u;
  }
  return h;
}

static size_t id_index_home(uint32_t id) {
  return (size_t)((id * 2654435761u) >> 7) & NT4_TOPIC_INDEX_MASK;
}

static void name_index_insert(size_t slot) {
  if (s_name_index_dirty) {
    return;  // the pending rebuild covers it
  }
  size_t i = s_topics[slot].name_hash & NT4_TOPIC_INDEX_MASK;
  while (s_name_index[i] != 0) {
    i = (i + 1) & NT4_TOPIC_INDEX_MASK;
  }
  s_name_index[i] = (uint16_t)(slot + 1);
}

static void id_index_insert(size_t slot) {
  size_t i = id_index_home(s_topics[slot].id);
  while (s_id_index[i] != 0) {
    i = (i + 1) & NT4_TOPIC_INDEX_MASK;
  }
  s_id_index[i] = (uint16_t)(slot + 1);
}

// Inserting in slot order keeps equal ids (e.g. every local-only topic
// shares NT4_LOCAL_ONLY_TOPIC_ID, and every entry without a server id shares
// NT4_STALE_TOPIC_ID until it is announced again) probed in slot order, so
// find_by_id() still returns the lowest slot -- exactly what the linear
// scan it replaced did.
static void rebuild_name_index(void) {
  memset(s_name_index, 0, sizeof(s_name_index));
  s_name_index_dirty = false;
  for (size_t slot = 0; slot < s_topic_count; ++slot) {
    name_index_insert(slot);
  }
}

static void rebuild_id_index(void) {
  memset(s_id_index, 0, sizeof(s_id_index));
  for (size_t slot = 0; slot < s_topic_count; ++slot) {
    id_index_insert(slot);
  }
  s_id_index_dirty = false;
}

// Appends a slot the caller has just filled in (name, name_hash, id) to
// both indexes.
static void index_new_topic(size_t slot) {
  name_index_insert(slot);
  if (!s_id_index_dirty) {
    id_index_insert(slot);  // appended after every existing slot, so order holds
  }
}

// The id of an entry that has none from the server: a topic kept from an earlier session and not
// announced again, or one whose id the server has since given to another topic (retire_id()).
// Never a real id, like NT4_LOCAL_ONLY_TOPIC_ID below.
#define NT4_STALE_TOPIC_ID (UINT32_MAX - 1)

static nt4_topic_t *find_by_id(uint32_t id) {
  if (s_id_index_dirty) {
    rebuild_id_index();
  }
  for (size_t i = id_index_home(id); s_id_index[i] != 0; i = (i + 1) & NT4_TOPIC_INDEX_MASK) {
    nt4_topic_t *topic = &s_topics[s_id_index[i] - 1];
    if (topic->id == id) {
      return topic;
    }
  }
  return NULL;
}

// O(1): probes the name index by hash_name(name), and only a slot whose
// stored hash matches is compared with names_equal() -- so the leading-
// slash-insensitive matching is exactly as before (equal names always hash
// equal; see hash_name()).
static nt4_topic_t *find_by_name(const char *name) {
  if (s_name_index_dirty) {
    rebuild_name_index();
  }
  const uint32_t hash = hash_name(name);
  for (size_t i = hash & NT4_TOPIC_INDEX_MASK; s_name_index[i] != 0;
       i = (i + 1) & NT4_TOPIC_INDEX_MASK) {
    nt4_topic_t *topic = &s_topics[s_name_index[i] - 1];
    if (topic->name_hash == hash && names_equal(topic->name, name)) {
      return topic;
    }
  }
  return NULL;
}

bool nt4_topics_get_updated_ms(const char *name, uint32_t *out_updated_ms) {
#if NT4_TOPIC_AGE_TRACKING
  const nt4_topic_t *topic = name != NULL ? find_by_name(name) : NULL;
  if (topic == NULL || out_updated_ms == NULL || !topic->valid) {
    return false;
  }
  *out_updated_ms = topic->updated_ms;
  return true;
#else
  (void)name;
  (void)out_updated_ms;
  return false;
#endif
}

bool nt4_topics_set_source_timestamp_us(uint32_t id, uint64_t source_timestamp_us) {
#if NT4_TOPIC_AGE_TRACKING
  nt4_topic_t *topic = find_by_id(id);
  if (topic == NULL)
    return false;
  topic->source_timestamp_us = source_timestamp_us;
  topic->has_source_timestamp = true;
  return true;
#else
  (void)id;
  (void)source_timestamp_us;
  return false;
#endif
}

bool nt4_topics_get_source_timestamp_us(const char *name, uint64_t *out_us) {
#if NT4_TOPIC_AGE_TRACKING
  const nt4_topic_t *topic = name != NULL ? find_by_name(name) : NULL;
  if (topic == NULL || out_us == NULL || !topic->has_source_timestamp) {
    return false;
  }
  *out_us = topic->source_timestamp_us;
  return true;
#else
  (void)name;
  (void)out_us;
  return false;
#endif
}

// The server has just given `id` to the topic `name`, so any other entry holding it is out of date:
// no unannounce comes for a topic this board only published, and a pinned entry refuses one. Left in
// place, the earlier slot would take the new topic's values. The entry keeps its name and value.
static void retire_id(uint32_t id, const nt4_topic_t *keep) {
  if (id >= NT4_STALE_TOPIC_ID) {
    return;  // the two ids the table keeps for itself, never a server's
  }
  // A scan, not find_by_id(): that would rebuild the id index on every announce of a reconnect.
  for (size_t slot = 0; slot < s_topic_count; ++slot) {
    if (s_topics[slot].id == id && &s_topics[slot] != keep) {
      s_topics[slot].id = NT4_STALE_TOPIC_ID;
      s_id_index_dirty = true;
    }
  }
}

void nt4_topics_announce(uint32_t id, const char *name, const char *type) {
  nt4_topic_t *topic = find_by_name(name);
  const bool is_new = topic == NULL;
  retire_id(id, topic);
  if (is_new) {
    if (s_topic_count >= NT4_MAX_TOPICS) {
      ++s_dropped_announces;
      // Counted for nt4_diagnostics() (durable: this one-off line can be
      // crowded out of the UDP log queue by the very announce burst that
      // filled the table). Visible once per table lifetime (a topic past the limit otherwise
      // just never works, indistinguishable from "never announced"), then
      // trace-only: a full table can see hundreds of these in one burst,
      // and the primary channel costs a blocking UART write per line.
      if (!s_reported_table_full) {
        s_reported_table_full = true;
        debug_log_linef(
            "[NT4] topic table full (%d): dropping announces for new topics, first: %s\n",
            NT4_MAX_TOPICS, name);
      } else {
        debug_log_trace_linef("[NT4] topic table full, dropping announce: %s", name);
      }
      return;
    }
    topic = &s_topics[s_topic_count++];
    topic->string_array_slot = -1;  // see s_string_array_pool's comment
    // A genuinely NEW topic entered the table -- the only event that can
    // make a previously-complete re-scan find something it didn't before
    // (a re-announce of an existing name cannot). Bump the revision so a
    // caller gating scans on it knows to look again.
    ++s_revision;
  }

  if (!is_new && strncmp(topic->type, type, sizeof(topic->type) - 1) != 0) {
    // Same name, different type: the publisher republished it as a
    // different type (an NT4 topic's type is fixed per publish). Anything
    // that inspected this topic's type or value -- a discovery scan
    // or a value that couldn't be read as
    // the old type -- needs to look again, and the revision is how it
    // finds out. A re-announce with the same type (every reconnect) still
    // doesn't bump it.
    ++s_revision;
  }

  if (!is_new && topic->id != id) {
    s_id_index_dirty = true;  // see find_by_id()
  }
  topic->id = id;
  strncpy(topic->name, name, sizeof(topic->name) - 1);
  topic->name[sizeof(topic->name) - 1] = '\0';
  // From the stored (possibly truncated) copy, not the argument, so the
  // hash always describes exactly what names_equal() will compare against.
  // (For an existing topic this can't change: it was only found because
  // its normalized name equals this one's, which is what's hashed.)
  topic->name_hash = hash_name(topic->name);
  strncpy(topic->type, type, sizeof(topic->type) - 1);
  topic->type[sizeof(topic->type) - 1] = '\0';
  if (is_new) {
    index_new_topic((size_t)(topic - s_topics));
  }
  // Trace channel (UDP queue only), never the primary debug_log_linef():
  // that one printfs to the blocking 115200-baud UART (~8ms for a line
  // this long) AND republishes the line to the NT4 server over the same
  // TCP connection the announces are arriving on. Once per topic across a
  // ~232-topic custom-page burst that was seconds of main-loop stall plus
  // hundreds of extra TX writes -- enough on its own for the server's
  // WebSocket keepalive to time the connection out. Only a brand-new topic is logged by
  // default; a re-announce (every topic, on every reconnect) is verbose-only.
  if (is_new) {
    debug_log_trace_linef("[DriverStation] announced: %s type=%s id=%lu\n", topic->name,
                          topic->type, (unsigned long)topic->id);
  } else {
    DEBUG_LOG_TRACE("[DriverStation] re-announced: %s type=%s id=%lu\n", topic->name, topic->type,
                    (unsigned long)topic->id);
  }
}

// Never a real server-assigned id (see this function's own header comment
// for why one is needed at all): server ids commonly start small (0, 1,
// 2, ...) for a robot's own handful of topics, so a sentinel anywhere in
// that range risks a later real announce colliding with it in
// find_by_id() -- whichever entry happens to come first in s_topics[]
// would silently absorb value updates meant for the other. UINT32_MAX is
// as far from that range as a uint32_t id can get.
// An unannounce naming it is never honored (nor a pinned *_local() topic).
#define NT4_LOCAL_ONLY_TOPIC_ID UINT32_MAX

void nt4_topics_forget_ids(void) {
  for (size_t slot = 0; slot < s_topic_count; ++slot) {
    s_topics[slot].id = NT4_STALE_TOPIC_ID;
  }
  s_id_index_dirty = true;
}

// Frees a topic's slot.
static void evict_topic(nt4_topic_t *topic) {
  if (topic->string_array_slot >= 0) {
    s_string_array_pool[topic->string_array_slot].used = false;
  }
  // Compact: the last topic fills the hole, so slots stay dense (name_at()
  // callers still see "NULL means the end") and K stays the true count.
  nt4_topic_t *last = &s_topics[--s_topic_count];
  if (topic != last) {
    *topic = *last;
  }
  memset(last, 0, sizeof(*last));
  s_name_index_dirty = true;
  s_id_index_dirty = true;
  ++s_epoch;  // slots moved: every cached nt4_topic_ref_t must look again
}

void nt4_topics_drop_unannounced(const char *name) {
  nt4_topic_t *topic = find_by_name(name);
  if (topic != NULL && !topic->pinned && topic->id == NT4_STALE_TOPIC_ID) {
    evict_topic(topic);
  }
}

bool nt4_topics_unannounce(uint32_t id, const char *name) {
  if (name == NULL || id == NT4_LOCAL_ONLY_TOPIC_ID) {
    return false;
  }
  // The id AND the name must agree: a server that reuses an id for another topic within a session
  // must not evict the first one. (A topic whose session ended has no id to match.)
  nt4_topic_t *topic = find_by_id(id);
  if (topic == NULL || topic->pinned || !names_equal(topic->name, name)) {
    return false;
  }
  evict_topic(topic);
  DEBUG_LOG_TRACE("[DriverStation] unannounced: %s id=%lu\n", name, (unsigned long)id);
  return true;
}

bool nt4_topics_set_bool(uint32_t id, bool value) {
  nt4_topic_t *topic = find_by_id(id);
  if (topic == NULL)
    return false;
  topic->value.b = value;
  mark_value_stored(topic, NT4_VALUE_BOOLEAN);
  DEBUG_LOG_TRACE("[DriverStation] %s = %s\n", topic->name, value ? "true" : "false");
  return true;
}

bool nt4_topics_set_double(uint32_t id, double value) {
  nt4_topic_t *topic = find_by_id(id);
  if (topic == NULL)
    return false;
  topic->value.d = value;
  mark_value_stored(topic, NT4_VALUE_DOUBLE);
  DEBUG_LOG_TRACE("[DriverStation] %s = %f\n", topic->name, value);
  return true;
}

bool nt4_topics_set_int(uint32_t id, int64_t value) {
  nt4_topic_t *topic = find_by_id(id);
  if (topic == NULL)
    return false;
  topic->value.i = value;
  mark_value_stored(topic, NT4_VALUE_INT);
  DEBUG_LOG_TRACE("[DriverStation] %s = %ld\n", topic->name, (long)value);
  return true;
}

bool nt4_topics_set_string(uint32_t id, const char *value, size_t value_len) {
  nt4_topic_t *topic = find_by_id(id);
  if (topic == NULL)
    return false;
  if (!store_string_value(topic, value, value_len)) {
    return false;
  }
  mark_value_stored(topic, NT4_VALUE_STRING);
  DEBUG_LOG_TRACE("[DriverStation] %s = %s\n", topic->name, topic->value.s);
  return true;
}

// The entry for a self-published (local-only) topic, created -- pinned, never
// evicted by an unannounce -- the first time it is set. NULL if the table is full
// and the name is unseen. Shared by the nt4_topics_set_*_local() setters below.
static nt4_topic_t *find_or_create_local(const char *name, const char *type) {
  nt4_topic_t *topic = find_by_name(name);
  if (topic != NULL) {
    return topic;
  }
  if (s_topic_count >= NT4_MAX_TOPICS) {
    DEBUG_LOG_TRACE("[NT4] topic table full, dropping local set: %s\n", name);
    return NULL;
  }
  topic = &s_topics[s_topic_count++];
  topic->string_array_slot = -1;  // see s_string_array_pool's comment
  topic->id = NT4_LOCAL_ONLY_TOPIC_ID;
  topic->pinned = true;
  strncpy(topic->name, name, sizeof(topic->name) - 1);
  topic->name[sizeof(topic->name) - 1] = '\0';
  topic->name_hash = hash_name(topic->name);
  strncpy(topic->type, type, sizeof(topic->type) - 1);
  topic->type[sizeof(topic->type) - 1] = '\0';
  index_new_topic((size_t)(topic - s_topics));
  // Same new-topic event as nt4_topics_announce()'s own bump above.
  ++s_revision;
  return topic;
}

void nt4_topics_set_string_local(const char *name, const char *type, const char *value) {
  nt4_topic_t *topic = find_or_create_local(name, type);
  if (topic == NULL) {
    return;
  }
  if (!store_string_value(topic, value, strlen(value))) {
    return;
  }
  mark_value_stored(topic, NT4_VALUE_STRING);
  DEBUG_LOG_TRACE("[NT4] %s = %s (local)\n", topic->name, topic->value.s);
}

void nt4_topics_set_double_local(const char *name, double value) {
  nt4_topic_t *topic = find_or_create_local(name, "double");
  if (topic == NULL) {
    return;
  }
  topic->value.d = value;
  mark_value_stored(topic, NT4_VALUE_DOUBLE);
  DEBUG_LOG_TRACE("[NT4] %s = %f (local)\n", topic->name, value);
}

void nt4_topics_set_bool_local(const char *name, bool value) {
  nt4_topic_t *topic = find_or_create_local(name, "boolean");
  if (topic == NULL) {
    return;
  }
  topic->value.b = value;
  mark_value_stored(topic, NT4_VALUE_BOOLEAN);
  DEBUG_LOG_TRACE("[NT4] %s = %s (local)\n", topic->name, value ? "true" : "false");
}

bool nt4_topics_set_raw(uint32_t id, const uint8_t *value, size_t value_len) {
  nt4_topic_t *topic = find_by_id(id);
  if (topic == NULL)
    return false;
  if (value_len > sizeof(topic->value.raw)) {
    return false;
  }
  memcpy(topic->value.raw, value, value_len);
  topic->raw_len = value_len;
  mark_value_stored(topic, NT4_VALUE_RAW);
  // Logged as hex, not just a byte count, so a raw-topic decode (e.g.
  // NT4ControlWordBoolBox's bit masking) can be checked by eye against
  // the actual bytes received, rather than trusting the decode blindly.
  //
  // At most once per NT4_RAW_DUMP_INTERVAL_MS per topic (the first value
  // always). Dumping every value meant formatting and queueing ~750 lines a
  // second under 250 Hz CTRE swerve telemetry (three struct topics), which
  // crowded everything else out of the UDP log queue. This is a trace line (UDP
  // only), never published to the server.
  raw_dump_state_t *dump_state = raw_dump_state_for(id);
  if (dump_state == NULL) {
    return true;
  }
  ++dump_state->updates_since_dump;
  const uint32_t now = now_ms();
  if (!dump_state->dumped || now - dump_state->last_ms >= NT4_RAW_DUMP_INTERVAL_MS) {
    const uint32_t updates = dump_state->updates_since_dump;
    dump_state->dumped = true;
    dump_state->last_ms = now;
    dump_state->updates_since_dump = 0;
    char hex[3 * 16 + 1];
    size_t hex_len = 0;
    const size_t print_len = value_len < 16 ? value_len : 16;
    for (size_t i = 0; i < print_len; ++i) {
      hex_len += (size_t)snprintf(hex + hex_len, sizeof(hex) - hex_len, "%02x ", value[i]);
    }
    debug_log_trace_linef(
        "[DriverStation] %s = <raw %zu bytes: %s%s> (%lu update%s since the last dump)\n",
        topic->name, value_len, hex, value_len > print_len ? "..." : "", (unsigned long)updates,
        updates == 1 ? "" : "s");
  }
  return true;
}

bool nt4_topics_set_string_array(uint32_t id, const uint8_t *packed, size_t packed_len,
                                 size_t element_count) {
  nt4_topic_t *topic = find_by_id(id);
  if (topic == NULL)
    return false;
  // The large entries hold an option list (NT4_STRING_ARRAY_ENTRY_MAX); the camera
  // "mjpg:" path is bounded tighter by its decoder (NT4_STRING_ARRAY_VALUE_MAX).
  if (packed_len > NT4_STRING_ARRAY_ENTRY_MAX || element_count > NT4_STRING_ARRAY_MAX_ELEMENTS) {
    return false;
  }

  // An entry too small for the new value, or no value at all (an empty array needs no
  // storage: readers treat "array, no slot" as count 0), gives its entry up first.
  int slot = topic->string_array_slot;
  if (slot >= 0 && (element_count == 0 || packed_len > (slot < NT4_STRING_ARRAY_SMALL_SLOTS
                                                            ? NT4_STRING_ARRAY_VALUE_MAX
                                                            : NT4_STRING_ARRAY_ENTRY_MAX))) {
    s_string_array_pool[slot].used = false;
    slot = -1;
  }
  if (slot < 0 && element_count != 0) {
    // First free entry big enough, smallest class first.
    for (int i = packed_len > NT4_STRING_ARRAY_VALUE_MAX ? NT4_STRING_ARRAY_SMALL_SLOTS : 0;
         i < NT4_STRING_ARRAY_POOL_SIZE; ++i) {
      if (!s_string_array_pool[i].used) {
        slot = i;
        s_string_array_pool[i].used = true;
        break;
      }
    }
    if (slot < 0) {
      // Visible once per table lifetime, matching s_reported_table_full's
      // own convention -- string[] is rare enough that hitting this at all
      // is worth knowing about, but a burst of them shouldn't compete with
      // higher-value lines for the UDP log queue.
      if (!s_string_array_pool_full_logged) {
        s_string_array_pool_full_logged = true;
        debug_log_linef("[NT4] string[] pool full (%d), dropping value for: %s\n",
                        NT4_STRING_ARRAY_POOL_SIZE, topic->name);
      } else {
        debug_log_trace_linef("[NT4] string[] pool full, dropping value for: %s", topic->name);
      }
      topic->string_array_slot = -1;  // (a topic that outgrew its entry loses its old value)
      topic->valid = false;
      return false;
    }
  }
  topic->string_array_slot = (int8_t)slot;

  if (slot >= 0) {
    memcpy(string_array_data(slot), packed, packed_len);
    s_string_array_pool[slot].packed_len = (uint16_t)packed_len;
    s_string_array_pool[slot].element_count = (uint8_t)element_count;
  }
  mark_value_stored(topic, NT4_VALUE_STRING_ARRAY);
  DEBUG_LOG_TRACE("[DriverStation] %s = <string[%lu]>\n", topic->name,
                  (unsigned long)element_count);
  return true;
}

const char *nt4_topics_name_of_id(uint32_t id) {
  const nt4_topic_t *topic = find_by_id(id);
  return topic != NULL ? topic->name : NULL;
}

static bool read_bool(const nt4_topic_t *topic, bool *value) {
  if (topic == NULL || value == NULL || !topic->valid || topic->value_type != NT4_VALUE_BOOLEAN) {
    return false;
  }
  *value = topic->value.b;
  return true;
}

static bool read_double(const nt4_topic_t *topic, double *value) {
  if (topic == NULL || value == NULL || !topic->valid || topic->value_type != NT4_VALUE_DOUBLE) {
    return false;
  }
  *value = topic->value.d;
  return true;
}

static bool read_int(const nt4_topic_t *topic, int64_t *value) {
  if (topic == NULL || value == NULL || !topic->valid || topic->value_type != NT4_VALUE_INT) {
    return false;
  }
  *value = topic->value.i;
  return true;
}

bool nt4_topics_get_bool(const char *name, bool *value) {
  return read_bool(name != NULL ? find_by_name(name) : NULL, value);
}

bool nt4_topics_get_double(const char *name, double *value) {
  return read_double(name != NULL ? find_by_name(name) : NULL, value);
}

bool nt4_topics_get_int(const char *name, int64_t *value) {
  return read_int(name != NULL ? find_by_name(name) : NULL, value);
}

static bool read_string(const nt4_topic_t *topic, char *out, size_t out_size) {
  if (topic == NULL || out == NULL || out_size == 0 || !topic->valid ||
      topic->value_type != NT4_VALUE_STRING) {
    return false;
  }
  const size_t length = strlen(topic->value.s);
  if (length >= out_size) {
    return false;
  }
  memcpy(out, topic->value.s, length + 1);
  return true;
}

bool nt4_topics_get_string(const char *name, char *out, size_t out_size) {
  return read_string(name != NULL ? find_by_name(name) : NULL, out, out_size);
}

// See nt4_topic_ref_t in the header. A found topic's slot is valid until the
// next reset or eviction (both bump s_epoch; otherwise slots never move and a
// slot's name never changes), so it's read directly; a miss is only retried once the revision says some new
// topic has appeared since.
static const nt4_topic_t *resolve_ref(nt4_topic_ref_t *ref, const char *name) {
  if (ref == NULL || name == NULL) {
    return NULL;
  }
  if (ref->epoch == s_epoch) {
    if (ref->slot_plus1 != 0) {
      return &s_topics[ref->slot_plus1 - 1];
    }
    if (ref->revision == s_revision) {
      return NULL;  // absent at the last look, and nothing new since
    }
  }
  const nt4_topic_t *topic = find_by_name(name);
  ref->epoch = s_epoch;
  ref->revision = s_revision;
  ref->slot_plus1 = topic != NULL ? (uint16_t)(topic - s_topics + 1) : 0;
  return topic;
}

bool nt4_topics_get_bool_ref(nt4_topic_ref_t *ref, const char *name, bool *value) {
  return read_bool(resolve_ref(ref, name), value);
}

bool nt4_topics_get_double_ref(nt4_topic_ref_t *ref, const char *name, double *value) {
  return read_double(resolve_ref(ref, name), value);
}

bool nt4_topics_get_int_ref(nt4_topic_ref_t *ref, const char *name, int64_t *value) {
  return read_int(resolve_ref(ref, name), value);
}

bool nt4_topics_get_string_ref(nt4_topic_ref_t *ref, const char *name, char *out, size_t out_size) {
  return read_string(resolve_ref(ref, name), out, out_size);
}

uint32_t nt4_topics_generation_ref(nt4_topic_ref_t *ref, const char *name) {
  const nt4_topic_t *topic = resolve_ref(ref, name);
  return topic != NULL && topic->valid ? topic->generation : 0;
}

static bool read_raw(const nt4_topic_t *topic, uint8_t *out, size_t out_size, size_t *out_len) {
  if (topic == NULL || out == NULL || out_len == NULL || !topic->valid ||
      topic->value_type != NT4_VALUE_RAW || topic->raw_len > out_size) {
    return false;
  }
  memcpy(out, topic->value.raw, topic->raw_len);
  *out_len = topic->raw_len;
  return true;
}

bool nt4_topics_get_raw(const char *name, uint8_t *out, size_t out_size, size_t *out_len) {
  return read_raw(name != NULL ? find_by_name(name) : NULL, out, out_size, out_len);
}

bool nt4_topics_get_raw_ref(nt4_topic_ref_t *ref, const char *name, uint8_t *out, size_t out_size,
                            size_t *out_len) {
  return read_raw(resolve_ref(ref, name), out, out_size, out_len);
}

static bool read_string_array_count(const nt4_topic_t *topic, size_t *out_count) {
  if (topic == NULL || out_count == NULL || !topic->valid ||
      topic->value_type != NT4_VALUE_STRING_ARRAY) {
    return false;
  }
  // No slot = an empty array (see nt4_topics_set_string_array()).
  *out_count = topic->string_array_slot < 0
                   ? 0
                   : s_string_array_pool[topic->string_array_slot].element_count;
  return true;
}

bool nt4_topics_get_string_array_count(const char *name, size_t *out_count) {
  return read_string_array_count(name != NULL ? find_by_name(name) : NULL, out_count);
}

bool nt4_topics_get_string_array_count_ref(nt4_topic_ref_t *ref, const char *name,
                                           size_t *out_count) {
  return read_string_array_count(resolve_ref(ref, name), out_count);
}

static bool read_string_array_element(const nt4_topic_t *topic, size_t index, char *out,
                                      size_t out_size) {
  if (topic == NULL || out == NULL || out_size == 0 || !topic->valid ||
      topic->value_type != NT4_VALUE_STRING_ARRAY || topic->string_array_slot < 0) {
    return false;
  }
  const nt4_string_array_entry_t *entry = &s_string_array_pool[topic->string_array_slot];
  if (index >= entry->element_count) {
    return false;
  }
  // Elements are packed NUL-terminated, back-to-back (see
  // nt4_msgpack_read_string_array_strict()) -- walk to the index-th one.
  const uint8_t *p = string_array_data(topic->string_array_slot);
  const uint8_t *end = p + entry->packed_len;
  for (size_t i = 0; i < index; ++i) {
    p += strlen((const char *)p) + 1;
    if (p > end) {
      return false;
    }
  }
  const size_t length = strlen((const char *)p);
  if (length >= out_size) {
    return false;
  }
  memcpy(out, p, length + 1);
  return true;
}

bool nt4_topics_get_announced_type(const char *name, char *out, size_t out_size) {
  const nt4_topic_t *topic = name != NULL ? find_by_name(name) : NULL;
  if (topic == NULL || out == NULL || out_size == 0) {
    return false;
  }
  const size_t length = strlen(topic->type);
  if (length >= out_size) {
    return false;
  }
  memcpy(out, topic->type, length + 1);
  return true;
}

bool nt4_topics_get_string_array_element(const char *name, size_t index, char *out,
                                         size_t out_size) {
  return read_string_array_element(name != NULL ? find_by_name(name) : NULL, index, out, out_size);
}

bool nt4_topics_get_string_array_element_ref(nt4_topic_ref_t *ref, const char *name, size_t index,
                                             char *out, size_t out_size) {
  return read_string_array_element(resolve_ref(ref, name), index, out, out_size);
}

bool nt4_topics_has_value(const char *name) {
  const nt4_topic_t *topic = name != NULL ? find_by_name(name) : NULL;
  return topic != NULL && topic->valid;
}

nt4_topic_readiness_t nt4_topics_readiness(const char *name, nt4_value_type_t expected_type) {
  const nt4_topic_t *topic = name != NULL ? find_by_name(name) : NULL;
  if (topic == NULL) {
    return NT4_TOPIC_ABSENT;
  }
  if (topic->valid && topic->value_type == expected_type) {
    return NT4_TOPIC_READY;
  }
  return NT4_TOPIC_PENDING;
}
