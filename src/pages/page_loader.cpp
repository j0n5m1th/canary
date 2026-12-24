#include "pages/page_loader.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "debug_log.h"
#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_status_topics.h"
#include "nt4/nt4_publish.h"
#include "pages/page_def_json.h"
#include "pages/page_manager.h"
#include "pages/swipe_tiers.h"
#include "radio/radio_client.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "systemcore_status/hwmon_client.h"
#include "systemcore_status/wifi_ap_client.h"
#include "wpilib/control_word.h"

static_assert(PAGE_DEF_MAX_WIDGETS == PAGE_MAX_WIDGETS, "a definition's widgets are a page's");
// Every widget on the page may hold one dynamic publisher (toggle, slider, command button,
// selectable), and a save running over it holds two (log_store/log_turn.h).
static_assert(NT4_DYNAMIC_PUBLISHER_MAX >= PAGE_MAX_WIDGETS + 2,
              "NT4_DYNAMIC_PUBLISHER_MAX (nt4/nt4_publish.h) must be at least PAGE_MAX_WIDGETS "
              "(pages/page.h) plus the two save signals: raise it to match");

namespace {

// One page definition topic the board has seen: /Canary/Pages/<key> (every board's), or this
// board's own /Canary/Devices/<id>/Pages/<key>, which takes the key over.
struct KeyEntry {
  bool in_use;
  bool own;            // under this board's own prefix
  bool announced;      // announced in the current connection, so `id` is current
  bool usable;         // a valid key, not a built-in page's, announced as a string
  bool removal_armed;  // unannounced while connected: goes at removal_at_ms
  int8_t slot;         // the page slot holding its last good definition, or -1
  uint32_t id;
  uint32_t removal_at_ms;
  char key[PAGE_DEF_KEY_MAX + 1];
  char status[PAGE_LOADER_STATUS_TEXT_MAX];
};

enum class Shadow : uint8_t { kShown, kByOwnPage, kByOrder };

// One page: its parsed definition and the descriptors the page manager reads.
struct PageSlot {
  bool in_use;
  bool removing;    // freed once a registration without it has gone through
  Shadow shadowed;  // why it is not registered, if it is not
  bool own;         // from this board's own prefix
  char key[PAGE_DEF_KEY_MAX + 1];
  page_def_t def;
  WidgetDescriptor widgets[PAGE_DEF_MAX_WIDGETS];
  GridCell portrait_cells[PAGE_DEF_MAX_WIDGETS];
};

KeyEntry s_keys[PAGE_LOADER_MAX_KEYS];
PageSlot s_slots[PAGE_LOADER_MAX_PAGES];
// The registered (sorted) copies the page manager searches; they point into the slots.
PageDescriptor s_registered[PAGE_LOADER_MAX_PAGES];
size_t s_registered_count = 0;

// An arriving value is parsed here, so a definition that fails to parse never
// touches the good version a slot holds.
page_def_t s_scratch;
// A replacement for the page on screen, applied by page_loader_poll() (it
// rebuilds the page's widgets, which must not happen in the receive path).
page_def_t s_staged;
int s_staged_slot = -1;
uint32_t s_last_replace_ms = 0;
bool s_replaced_before = false;

uint32_t s_now_ms = 0;  // the time of the last poll (the router callbacks have no clock)
bool s_was_connected = false;
uint32_t s_connected_at_ms = 0;
uint32_t s_last_announce_ms = 0;
bool s_sweep_pending = false;
bool s_registration_dirty = false;

// Notes for the status that belong to no key.
unsigned s_untracked_count = 0;
char s_untracked_key[PAGE_DEF_KEY_MAX + 1] = {};

void status_changed() {
  nt4_status_topic_changed(NT4_STATUS_PAGES);
}

void set_status(KeyEntry &entry, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(entry.status, sizeof(entry.status), fmt, ap);
  va_end(ap);
  status_changed();
}

KeyEntry *find_key(const char *key, bool own) {
  for (KeyEntry &entry : s_keys) {
    if (entry.in_use && entry.own == own && strcmp(entry.key, key) == 0) {
      return &entry;
    }
  }
  return nullptr;
}

KeyEntry *find_id(uint32_t id) {
  for (KeyEntry &entry : s_keys) {
    if (entry.in_use && entry.announced && entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

// What a kind reads from the board's own sources, if anything: the descriptor member to set and the
// function to set it to. The constructors pick the member by the function's type, so a table row
// reads `WIRE(systemcore_diag_provide_eth_ip)`. The ControlWord row also names its topic, so no
// wiring case below touches anything beyond the provider members.
enum class WireAs : uint8_t {
  kNone,
  kText,
  kWrappedText,
  kDouble,
  kBool,
  kChannelStatus,
  kReadout,
  kCanStatus,
  kCanivoreStatus,
  kControlWord
};

// A field of a struct topic: the accessor plus the topic it decodes, both named by the table row.
struct ControlWordWire {
  ControlWordFieldAccessor accessor;
  const char *topic;
};

struct KindWire {
  WireAs as;
  union {
    LocalKeyValueProvider text;
    LocalDoubleProvider dbl;
    LocalBoolProvider flag;
    channel_status_provider_t channel;
    readout_provider_t readout;
    can_status_provider_t can_status;
    canivore_status_provider_t canivore;
    ControlWordWire control_word;
  };
  constexpr KindWire() : as(WireAs::kNone), text(nullptr) {}
  constexpr KindWire(LocalKeyValueProvider f) : as(WireAs::kText), text(f) {}
  constexpr KindWire(LocalDoubleProvider f) : as(WireAs::kDouble), dbl(f) {}
  constexpr KindWire(LocalBoolProvider f) : as(WireAs::kBool), flag(f) {}
  constexpr KindWire(channel_status_provider_t f) : as(WireAs::kChannelStatus), channel(f) {}
  constexpr KindWire(readout_provider_t f) : as(WireAs::kReadout), readout(f) {}
  constexpr KindWire(can_status_provider_t f) : as(WireAs::kCanStatus), can_status(f) {}
  constexpr KindWire(canivore_status_provider_t f) : as(WireAs::kCanivoreStatus), canivore(f) {}
  static constexpr KindWire wrapped(LocalKeyValueProvider f) {
    return KindWire(f, WireAs::kWrappedText);
  }
  static constexpr KindWire field_of_control_word(ControlWordFieldAccessor f, const char *topic) {
    return KindWire(f, topic);
  }

private:
  constexpr KindWire(LocalKeyValueProvider f, WireAs a) : as(a), text(f) {}
  constexpr KindWire(ControlWordFieldAccessor f, const char *topic)
      : as(WireAs::kControlWord), control_word{f, topic} {}
};

struct KindEntry {
  WidgetType type;
  KindWire wire;
};

#define NO_WIRE KindWire()
#define WIRE(fn) KindWire(fn)
#define WIRE_WRAPPED(fn) KindWire::wrapped(fn)
#define WIRE_CONTROL_WORD(fn, topic) KindWire::field_of_control_word(fn, topic)

// The widget and the wiring of each kind, indexed by page_def_kind_t (the list is page_kinds.def).
const KindEntry kKinds[] = {
#define PAGE_KIND(id, name, label, required, optional, widget, wire) {WidgetType::widget, wire},
#include "pages/page_kinds.def"
#undef PAGE_KIND
};
static_assert(sizeof(kKinds) / sizeof(kKinds[0]) == PAGE_DEF_KIND_COUNT,
              "page_kinds.def lists every kind once");

#undef NO_WIRE
#undef WIRE
#undef WIRE_WRAPPED
#undef WIRE_CONTROL_WORD

// The parser stores a kind only when its `type` string matched a kKindNames
// entry and fails the page otherwise (page_def_json.c), so every kind that
// reaches these two functions is in range -- the same trust page_manager.cpp
// puts in the parser for the widget factory's table. Out of range here is a caller
// bug, and there is no WidgetType that honestly means "not a widget": the
// static_assert above already pins kKinds against the kind list.
WidgetType widget_type_for(page_def_kind_t kind) {
  return kKinds[kind].type;
}

// A preset reads one of the board's own sources; the page names none, so the loader supplies it: the
// same wiring the built-in pages use (src/pages/builtin/*.json).
void wire_preset(WidgetDescriptor &wd, page_def_kind_t kind) {
  const KindWire &wire = kKinds[kind].wire;
  switch (wire.as) {
    case WireAs::kNone:
      break;
    case WireAs::kText:
      wd.provider = wire.text;
      break;
    case WireAs::kWrappedText:
      wd.provider = wire.text;
      wd.wrap_value = true;  // a console line is as long as it is
      wd.compact_text = true;
      break;
    case WireAs::kDouble:
      wd.double_provider = wire.dbl;
      break;
    case WireAs::kBool:
      wd.bool_provider = wire.flag;
      break;
    case WireAs::kChannelStatus:
      wd.channel_status_provider = wire.channel;
      break;
    case WireAs::kReadout:
      wd.readout_provider = wire.readout;
      break;
    case WireAs::kCanStatus:
      wd.can_status_provider = wire.can_status;
      break;
    case WireAs::kCanivoreStatus:
      wd.canivore_status_provider = wire.canivore;
      break;
    case WireAs::kControlWord:
      wd.topic = wire.control_word.topic;
      wd.control_word_field = wire.control_word.accessor;
      break;
  }
}

// Fills a slot's widget descriptors and portrait cells from its definition.
void build_descriptors(PageSlot &slot) {
  const page_def_t &def = slot.def;
  for (uint8_t i = 0; i < def.widget_count; ++i) {
    const page_def_widget_t &w = def.widgets[i];
    WidgetDescriptor &wd = slot.widgets[i];
    wd = WidgetDescriptor{};
    wd.topic = w.topic[0] != '\0' ? w.topic : nullptr;
    wd.label = w.label;
    wd.type = widget_type_for(w.kind);
    wd.col = w.landscape.col;
    wd.row = w.landscape.row;
    wd.col_span = w.landscape.col_span;
    wd.row_span = w.landscape.row_span;
    if (w.has_range) {
      wd.min_value = w.min;
      wd.max_value = w.max;
    }
    wd.decimals = w.decimals;
    wd.invert = w.invert;
    wd.unit = w.unit[0] != '\0' ? w.unit : nullptr;
    wire_preset(wd, w.kind);
    slot.portrait_cells[i] =
        GridCell{w.portrait.col, w.portrait.row, w.portrait.col_span, w.portrait.row_span};
  }
}

PageDescriptor descriptor_for(PageSlot &slot) {
  PageDescriptor page{slot.key, slot.def.grid_cols, slot.def.grid_rows, slot.widgets,
                      slot.def.widget_count};
  if (!slot.def.portrait_same) {
    page.portrait_grid_cols = slot.def.portrait_grid_cols;
    page.portrait_grid_rows = slot.def.portrait_grid_rows;
    page.portrait_cells = slot.portrait_cells;
  }
  page.hidden = slot.def.hidden;
  return page;
}

// Swipe order: visible pages by `order`, then every hidden page (its `order` is ignored) by key.
// At the same `order` this board's own page comes first, so it wins the clash.
bool comes_before(const PageSlot &a, const PageSlot &b) {
  if (a.def.hidden != b.def.hidden) {
    return b.def.hidden;
  }
  if (!a.def.hidden && a.def.order != b.def.order) {
    return a.def.order < b.def.order;
  }
  if (a.own != b.own) {
    return a.own;
  }
  return strcmp(a.key, b.key) < 0;
}

KeyEntry *entry_for_slot(size_t slot) {
  for (KeyEntry &entry : s_keys) {
    if (entry.in_use && entry.slot == static_cast<int8_t>(slot)) {
      return &entry;
    }
  }
  return nullptr;
}

// The slot a key's page comes from: this board's own if it has one, else the common one.
const PageSlot *effective_slot(const char *key) {
  const PageSlot *found = nullptr;
  for (const PageSlot &slot : s_slots) {
    if (slot.in_use && !slot.removing && strcmp(slot.key, key) == 0 &&
        (found == nullptr || slot.own)) {
      found = &slot;
    }
  }
  return found;
}

// The slot the registered page of that key was built from, or nullptr.
const PageSlot *registered_slot(const char *key) {
  for (size_t i = 0; i < s_registered_count; ++i) {
    if (strcmp(s_registered[i].key, key) != 0) {
      continue;
    }
    for (const PageSlot &slot : s_slots) {
      if (s_registered[i].widgets == slot.widgets) {
        return &slot;
      }
    }
  }
  return nullptr;
}

// Rebuilds the registered copies (every live slot, in swipe order) and hands
// them to the page manager.
void register_pages() {
  size_t order[PAGE_LOADER_MAX_PAGES];
  size_t count = 0;
  for (size_t i = 0; i < PAGE_LOADER_MAX_PAGES; ++i) {
    PageSlot &slot = s_slots[i];
    if (!slot.in_use || slot.removing) {
      continue;
    }
    if (effective_slot(slot.key) != &slot) {
      KeyEntry *entry = entry_for_slot(i);
      if (slot.shadowed != Shadow::kByOwnPage && entry != nullptr) {
        set_status(*entry, "not shown: this device has its own page \"%s\"", slot.key);
      }
      slot.shadowed = Shadow::kByOwnPage;
      continue;
    }
    size_t at = count++;
    while (at > 0 && comes_before(s_slots[i], s_slots[order[at - 1]])) {
      order[at] = order[at - 1];
      --at;
    }
    order[at] = i;
  }
  // Two visible pages never share an `order` (the swipe target would be ambiguous): the first by key
  // keeps it, the others are held but not registered, and say so in the status.
  size_t kept = 0;
  const PageSlot *previous = nullptr;
  for (size_t i = 0; i < count; ++i) {
    PageSlot &slot = s_slots[order[i]];
    const bool clash =
        previous != nullptr && !slot.def.hidden && slot.def.order == previous->def.order;
    KeyEntry *entry = entry_for_slot(order[i]);
    if (clash) {
      if (slot.shadowed != Shadow::kByOrder && entry != nullptr) {
        set_status(*entry, "not shown: order %d is already used by \"%s\"", slot.def.order,
                   previous->key);
      }
    } else {
      if (slot.shadowed != Shadow::kShown && entry != nullptr) {
        set_status(*entry, "ok");
      }
      s_registered[kept++] = descriptor_for(slot);
      if (!slot.def.hidden) {
        previous = &slot;
      }
    }
    slot.shadowed = clash ? Shadow::kByOrder : Shadow::kShown;
  }
  s_registered_count = kept;
  page_manager_register_custom_pages(s_registered, s_registered_count);
}

// Takes a key's page away (now or, for the page manager's sake, at the next poll).
void remove_page(KeyEntry &entry) {
  if (entry.slot < 0) {
    return;
  }
  if (s_staged_slot == entry.slot) {
    s_staged_slot = -1;
  }
  s_slots[entry.slot].removing = true;
  entry.slot = -1;
  s_registration_dirty = true;
}

void forget_key(KeyEntry &entry) {
  remove_page(entry);
  entry.in_use = false;
  status_changed();
}

bool page_is_on_screen(const PageSlot &slot) {
  return strcmp(page_manager_active_page_key(), slot.key) == 0 &&
         registered_slot(slot.key) == &slot;
}

void apply_staged() {
  if (s_staged_slot < 0) {
    return;
  }
  PageSlot &slot = s_slots[s_staged_slot];
  s_staged_slot = -1;
  slot.def = s_staged;
  build_descriptors(slot);
  register_pages();
}

// A slot that is held but not registered (an order clash, or this board's own page has its key)
// must not read "ok": the next registration pass says again why it is not shown, or that it now is.
// Every reconnect re-sends every definition, so this is the common case, not a corner.
void set_ok(KeyEntry &entry, PageSlot &slot) {
  set_status(entry, "ok");
  if (slot.shadowed != Shadow::kShown) {
    slot.shadowed = Shadow::kShown;
    s_registration_dirty = true;
  }
}

// A new good definition for `entry`, already in s_scratch.
void accept_definition(KeyEntry &entry) {
  if (entry.slot >= 0) {
    PageSlot &slot = s_slots[entry.slot];
    if (std::memcmp(&slot.def, &s_scratch, sizeof(s_scratch)) == 0) {
      if (s_staged_slot == entry.slot) {
        s_staged_slot = -1;  // the latest is what is already showing
      }
      set_ok(entry, slot);
      return;
    }
    if (page_is_on_screen(slot)) {
      s_staged = s_scratch;  // rebuilt by page_loader_poll(); the latest wins
      s_staged_slot = entry.slot;
    } else {
      slot.def = s_scratch;  // not on screen: nothing points into it
      build_descriptors(slot);
      if (s_staged_slot == entry.slot) {
        s_staged_slot = -1;
      }
      s_registration_dirty = true;  // its order, grid or hidden flag may have changed
    }
    set_ok(entry, slot);
    return;
  }
  for (size_t i = 0; i < PAGE_LOADER_MAX_PAGES; ++i) {
    PageSlot &slot = s_slots[i];
    if (slot.in_use) {
      continue;
    }
    slot = PageSlot{};
    slot.in_use = true;
    slot.own = entry.own;
    snprintf(slot.key, sizeof(slot.key), "%s", entry.key);
    slot.def = s_scratch;
    build_descriptors(slot);
    entry.slot = static_cast<int8_t>(i);
    s_registration_dirty = true;
    set_status(entry, "ok");
    return;
  }
  set_status(entry, "not shown: the board holds at most %d custom pages", PAGE_LOADER_MAX_PAGES);
}

// --- the NT4 router -------------------------------------------------------------------

// The key part of a page definition topic's name, and whether it is under this board's own prefix;
// nullptr for any other topic.
const char *page_topic_key(const char *name, bool *own) {
  const char *const prefixes[] = {NT4_PAGES_TOPIC_PREFIX, device_topic(DEVICE_TOPIC_PAGES_PREFIX)};
  for (size_t i = 0; i < 2; ++i) {
    const size_t len = strlen(prefixes[i]);
    if (strncmp(name, prefixes[i], len) == 0) {
      *own = i == 1;
      return name + len;
    }
  }
  return nullptr;
}

nt4_route_t classify(const char *name, bool /*announcing*/) {
  bool own = false;
  return page_topic_key(name, &own) != nullptr ? NT4_ROUTE_CLAIM : NT4_ROUTE_TABLE;
}

void on_announce(uint32_t id, const char *name, const char *type) {
  bool own = false;
  const char *key = page_topic_key(name, &own);
  s_last_announce_ms = s_now_ms;
  KeyEntry *entry = find_key(key, own);
  if (entry == nullptr) {
    for (KeyEntry &candidate : s_keys) {
      if (!candidate.in_use) {
        entry = &candidate;
        break;
      }
    }
    if (entry == nullptr) {
      ++s_untracked_count;
      snprintf(s_untracked_key, sizeof(s_untracked_key), "%s", key);
      status_changed();
      return;
    }
    *entry = KeyEntry{};
    entry->in_use = true;
    entry->own = own;
    entry->slot = -1;
    snprintf(entry->key, sizeof(entry->key), "%s", key);
  }
  entry->announced = true;
  entry->removal_armed = false;
  entry->id = id;

  page_def_error_t err;
  entry->usable = false;
  if (strlen(key) >= sizeof(entry->key) || !page_def_check_key(key, strlen(key), &err)) {
    set_status(*entry, "key: %s", strlen(key) >= sizeof(entry->key) ? "over 31 bytes" : err.detail);
  } else if (swipe_tiers_key_collides(kSwipeTierCustom, key)) {
    set_status(*entry, "key: the same as a built-in page");
  } else if (strcmp(type, "string") != 0 && strcmp(type, "json") != 0) {
    set_status(*entry, "must be published as a string (announced as %s)", type);
  } else {
    entry->usable = true;
    if (entry->slot < 0) {
      set_status(*entry, "waiting for a value");
    }
  }
}

void on_unannounce(uint32_t id, const char *) {
  KeyEntry *entry = find_id(id);
  if (entry == nullptr) {
    return;
  }
  // The topic may come straight back (a publisher restarting): keep the page a while.
  entry->announced = false;
  entry->removal_armed = true;
  entry->removal_at_ms = s_now_ms + PAGE_LOADER_UNANNOUNCE_GRACE_MS;
}

bool owns(uint32_t id) {
  return find_id(id) != nullptr;
}

void on_string(uint32_t id, const char *text, size_t len) {
  KeyEntry *entry = find_id(id);
  if (entry == nullptr || !entry->usable) {
    return;  // its status already says why
  }
  if (len == 0) {
    remove_page(*entry);
    set_status(*entry, "no page (published as \"\")");
    return;
  }
  page_def_error_t err;
  if (!page_def_parse(text, len, &s_scratch, &err)) {
    char problem[PAGE_LOADER_STATUS_TEXT_MAX];
    page_def_error_format(&err, problem, sizeof(problem));
    set_status(*entry, "%s%s", problem, entry->slot >= 0 ? " (previous kept)" : "");
    return;
  }
  accept_definition(*entry);
}

void on_other_value(uint32_t id, uint64_t nt4_type) {
  KeyEntry *entry = find_id(id);
  if (entry != nullptr) {
    set_status(*entry, "must be published as a string (got NT4 type %u)",
               static_cast<unsigned>(nt4_type));
  }
}

void on_value_too_large(uint32_t id) {
  KeyEntry *entry = find_id(id);
  if (entry != nullptr) {
    set_status(*entry, "value too large to receive (over %d bytes)%s", PAGE_DEF_MAX_BYTES,
               entry->slot >= 0 ? " (previous kept)" : "");
  }
}

const nt4_router_t kRouter = {classify,  on_announce,    on_unannounce,     owns,
                              on_string, on_other_value, on_value_too_large};

// --- the status JSON ------------------------------------------------------------------

struct Writer {
  char *out;
  size_t size;
  size_t len;
  bool full;
};

void put(Writer &w, const char *text, size_t n) {
  if (w.full || w.len + n + 1 > w.size) {
    w.full = true;
    return;
  }
  memcpy(w.out + w.len, text, n);
  w.len += n;
  w.out[w.len] = '\0';
}

void put(Writer &w, const char *text) {
  put(w, text, strlen(text));
}

// A JSON string, escaped. All-or-nothing: on overflow the writer is rolled back
// to where the string started (the caller then stops adding).
void put_json_string(Writer &w, const char *text) {
  const size_t start = w.len;
  put(w, "\"");
  for (const unsigned char *c = reinterpret_cast<const unsigned char *>(text); *c && !w.full; ++c) {
    char esc[8];
    if (*c == '"' || *c == '\\') {
      esc[0] = '\\';
      esc[1] = static_cast<char>(*c);
      put(w, esc, 2);
    } else if (*c < 0x20) {
      snprintf(esc, sizeof(esc), "\\u%04x", *c);
      put(w, esc, 6);
    } else {
      put(w, reinterpret_cast<const char *>(c), 1);
    }
  }
  put(w, "\"");
  if (w.full) {
    w.len = start;
    w.out[w.len] = '\0';
  }
}

}  // namespace

WidgetType page_loader_widget_type(page_def_kind_t kind) {
  return widget_type_for(kind);
}

void page_loader_init() {
  for (KeyEntry &entry : s_keys) {
    entry = KeyEntry{};
  }
  for (PageSlot &slot : s_slots) {
    slot = PageSlot{};
  }
  s_registered_count = 0;
  s_staged_slot = -1;
  s_replaced_before = false;
  s_was_connected = false;
  s_sweep_pending = false;
  s_registration_dirty = false;
  s_untracked_count = 0;
  s_untracked_key[0] = '\0';
  nt4_router_set(&kRouter);
  nt4_subscribe_permanent(NT4_PAGES_TOPIC_PREFIX);
  nt4_subscribe_permanent(device_topic(DEVICE_TOPIC_PREFIX));
}

void page_loader_poll(uint32_t now_ms) {
  s_now_ms = now_ms;
  const bool connected = nt4_is_connected();
  if (connected != s_was_connected) {
    s_was_connected = connected;
    if (connected) {
      s_connected_at_ms = now_ms;
      s_sweep_pending = true;
    } else {
      // Topic ids belong to a connection. The pages stay (the board shows the
      // connecting page meanwhile); the reconnect sweep removes what the
      // server does not announce again.
      for (KeyEntry &entry : s_keys) {
        entry.announced = false;
        entry.removal_armed = false;
      }
    }
  }

  if (connected) {
    for (KeyEntry &entry : s_keys) {
      if (entry.in_use && entry.removal_armed &&
          static_cast<int32_t>(now_ms - entry.removal_at_ms) >= 0) {
        forget_key(entry);
      }
    }
    // After a reconnect the server announces every topic it has, in a burst with
    // no end marker: wait until page announces have stopped for a while.
    if (s_sweep_pending && now_ms - s_connected_at_ms >= PAGE_LOADER_SWEEP_MIN_MS &&
        now_ms - s_last_announce_ms >= PAGE_LOADER_SWEEP_QUIET_MS) {
      s_sweep_pending = false;
      // This board's own settings go the same way as pages: one the server no longer has (a robot
      // program restarted without it) must not go on overriding the common setting.
      nt4_forget_unannounced(device_topic(DEVICE_TOPIC_ACCENT_COLOR));
      nt4_forget_unannounced(device_topic(DEVICE_TOPIC_RENDER_ORIENTATION));
      nt4_forget_unannounced(device_topic(DEVICE_TOPIC_ACTIVE_PAGE));
      nt4_forget_unannounced(device_topic(DEVICE_TOPIC_EXCLUDED_PAGES));
      for (KeyEntry &entry : s_keys) {
        if (entry.in_use && !entry.announced) {
          forget_key(entry);
        }
      }
    }
  }

  if (s_staged_slot >= 0 &&
      (!s_replaced_before || now_ms - s_last_replace_ms >= PAGE_LOADER_REBUILD_INTERVAL_MS)) {
    s_replaced_before = true;
    s_last_replace_ms = now_ms;
    page_manager_replace_page(s_slots[s_staged_slot].key, apply_staged);
  }

  if (s_registration_dirty) {
    s_registration_dirty = false;
    // A key on screen whose page now comes from the other topic (this board's own appeared or
    // went) is rebuilt: re-registering alone would leave the old widgets up.
    char on_screen[PAGE_DEF_KEY_MAX + 1];
    snprintf(on_screen, sizeof(on_screen), "%s", page_manager_active_page_key());
    const PageSlot *before = registered_slot(on_screen);
    if (before != nullptr && effective_slot(on_screen) != nullptr &&
        effective_slot(on_screen) != before) {
      page_manager_replace_page(on_screen, register_pages);
    } else {
      register_pages();
    }
    // A removed page is off the screen now (the page manager re-found its page
    // by key during the registration); its storage can go.
    for (PageSlot &slot : s_slots) {
      if (slot.removing) {
        slot.in_use = false;
        slot.removing = false;
      }
    }
  }
}

const PageDescriptor *page_loader_pages(size_t *count) {
  *count = s_registered_count;
  return s_registered;
}

size_t page_loader_format_status(char *out, size_t out_size) {
  if (out == nullptr || out_size < 3) {
    return 0;
  }
  Writer w{out, out_size, 0, false};
  out[0] = '\0';
  put(w, "{\"pages\":{");
  bool first = true;
  for (const KeyEntry &entry : s_keys) {
    if (!entry.in_use) {
      continue;
    }
    const size_t mark = w.len;
    if (!first) {
      put(w, ",");
    }
    // "device/<key>" for this board's own topic: a key cannot contain '/', so it names no other.
    char name[sizeof("device/") + PAGE_DEF_KEY_MAX];
    snprintf(name, sizeof(name), "%s%s", entry.own ? "device/" : "", entry.key);
    put_json_string(w, name);
    put(w, ":");
    put_json_string(w, entry.status);
    if (w.full) {
      w.len = mark;  // drop this entry whole
      w.out[w.len] = '\0';
      break;
    }
    first = false;
  }
  w.full = false;
  put(w, "},\"notes\":[");
  bool first_note = true;
  char note[96];
  if (s_untracked_count > 0) {
    // A long key can cut the end of the note; it is advisory text.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif
    snprintf(note, sizeof(note),
             "%u page topic(s) over the %d the board tracks were ignored, last '%s'",
             s_untracked_count, PAGE_LOADER_MAX_KEYS, s_untracked_key);
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
    if (!first_note) {
      put(w, ",");
    }
    put_json_string(w, note);
  }
  put(w, "]}");
  if (w.full) {
    // Never leave half a document: fall back to the smallest valid one.
    snprintf(out, out_size, "{}");
    return strlen(out);
  }
  return w.len;
}

const nt4_router_t *page_loader_router() {
  return &kRouter;
}
