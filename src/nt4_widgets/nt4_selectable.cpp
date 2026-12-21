#include "uptime_ms.h"
#include "nt4_selectable.h"

#include <cstdio>
#include <cstring>

#include "pico/time.h"

#include "debug_log.h"
#include "nt4/networktables_ws.h"
#include "robot_contact/robot_contact.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_publish.h"
#include "nt4_widgets/nt4_tap_gate.h"

// The option limits are one number in two places: the NT4 layer's option-list
// store (what it keeps of the robot's string[]) and the widget's model.
static_assert(SelectableLimits::kMaxOptions == NT4_OPTION_LIST_MAX_ELEMENTS,
              "the widget's option limit must match the NT4 option-list store's");
static_assert(SelectableLimits::kMaxOptionBytes == NT4_OPTION_LIST_MAX_ELEMENT_LEN,
              "the widget's option length limit must match the NT4 option-list store's");

// ============================================================================
// Constructor
// ============================================================================

NT4Selectable::NT4Selectable(lv_obj_t *parent, const char *key, const char *topic,
                             SelectableMode mode)
    : mode_(mode) {
  std::strncpy(key_, key != nullptr ? key : "", sizeof(key_) - 1);

  const char *base = topic != nullptr ? topic : "";
  // "/selected/value" is the longest leaf: a base path too long for it to
  // fit a topic name is unusable, and must not be truncated into a
  // DIFFERENT topic's name. Such a widget has no subscriptions and no
  // publisher and stays at "--".
  const bool fits =
      base[0] != '\0' && std::strlen(base) + std::strlen("/selected/value") < NT4_TOPIC_NAME_MAX;
  if (fits) {
    std::snprintf(options_topic_, sizeof(options_topic_), "%s/options", base);
    std::snprintf(value_topic_, sizeof(value_topic_), "%s/selected/value", base);
    std::snprintf(default_topic_, sizeof(default_topic_), "%s/default", base);

    // The page holds one subscription for this widget, not to its descriptor topic: every NT4
    // subscription the board sends is a prefix match, so ONE subscription to "<base>/" delivers
    // all of the leaves above (and .type); the server never echoes our own selected/tune.
    std::snprintf(prefix_topic_, sizeof(prefix_topic_), "%s/", base);

    char tune_topic[kLeafTopicMax];
    std::snprintf(tune_topic, sizeof(tune_topic), "%s/selected/tune", base);
    pubuid_ = nt4_publish_string_start(tune_topic);
  }

  view_ = button_group_mode() ? create_button_group_view(parent, key_, *this)
                              : create_selectable_view(parent, key_, *this);
  state_.on_link(false, false, pubuid_ != NT4_INVALID_PUBUID);
  view_->show_card(state_.card());
  dirty_ = false;
}

// ============================================================================
// Destructor
// ============================================================================

NT4Selectable::~NT4Selectable() {
  // The picker's overlay lives on lv_layer_top(), outside the page
  // container the page manager deletes: take it down explicitly so a page
  // change / disconnect / withdrawn custom page can never orphan it.
  picker_.close();
  if (view_ != nullptr) {
    view_->close_picker();
    delete view_;
    view_ = nullptr;
  }

  nt4_publish_string_stop(pubuid_);  // ignores NT4_INVALID_PUBUID
}

// ============================================================================
// Poll
// ============================================================================

uint32_t NT4Selectable::now_ms() const {
  return uptime_ms();
}

bool NT4Selectable::update_link() {
  // The card tracks the gate's conditions (src/nt4_widgets/nt4_tap_gate.h) one by one because it
  // renders them separately. A locked board (the robot is enabled, robot_contact::locked()) looks
  // and acts like an unsynced one: it shows what the robot has selected and offers no picker.
  // The send itself (send_selection()) asks the shared predicate directly.
  const bool connected = nt4_is_connected();
  const bool synced = nt4_clock_sync_has_offset() && !robot_contact::locked();
  if (connected == link_connected_ && synced == link_synced_) {
    return false;
  }
  link_connected_ = connected;
  link_synced_ = synced;
  state_.on_link(connected, synced, pubuid_ != NT4_INVALID_PUBUID);
  return true;
}

void NT4Selectable::read_options() {
  size_t count = 0;
  if (!nt4_get_string_array_count_ref(&options_ref_, options_topic_, &count)) {
    state_.invalidate_options();  // not a string[] (yet)
    return;
  }

  state_.begin_options();
  char text[SelectableLimits::kOptionBufBytes];
  for (size_t i = 0; i < count; ++i) {
    if (nt4_get_string_array_element_ref(&options_ref_, options_topic_, i, text, sizeof(text))) {
      state_.add_option(text);
    }
  }
  state_.end_options();

  if (state_.options().truncated()) {
    if (!logged_truncated_) {
      logged_truncated_ = true;
      debug_log_trace_linef(
          "[Selectable] %s: options beyond %u, or longer than %u bytes, are ignored",
          options_topic_, static_cast<unsigned>(SelectableLimits::kMaxOptions),
          static_cast<unsigned>(SelectableLimits::kMaxOptionBytes));
    }
  } else {
    logged_truncated_ = false;
  }
}

void NT4Selectable::read_value() {
  char text[NT4_STRING_VALUE_MAX];
  if (nt4_get_string_ref(&value_ref_, value_topic_, text, sizeof(text))) {
    state_.on_value(text);
  } else {
    state_.clear_value();
  }
}

void NT4Selectable::read_default() {
  char text[NT4_STRING_VALUE_MAX];
  if (nt4_get_string_ref(&default_ref_, default_topic_, text, sizeof(text))) {
    state_.on_default(text);
  } else {
    state_.on_default(nullptr);
  }
}

void NT4Selectable::poll() {
  bool changed = update_link();

  // The button group's tap feedback ends on its own deadline.
  if (direct_flash_ && selectable_detail::reached(now_ms(), direct_flash_until_ms_)) {
    direct_flash_ = false;
    flash_index_ = -1;
    changed = true;
  }

  // Each topic is read only when its value generation moved (0 = no value).
  // A topic that vanished (generation back to 0) is read as "no value".
  uint32_t generation = nt4_value_generation_ref(&options_ref_, options_topic_);
  if (generation != options_generation_) {
    options_generation_ = generation;
    read_options();
    changed = true;
  }
  generation = nt4_value_generation_ref(&value_ref_, value_topic_);
  if (generation != value_generation_) {
    value_generation_ = generation;
    read_value();
    changed = true;
  }
  generation = nt4_value_generation_ref(&default_ref_, default_topic_);
  if (generation != default_generation_) {
    default_generation_ = generation;
    read_default();
    changed = true;
  }

  if (changed || dirty_) {
    dirty_ = false;
    view_->show_card(state_.card());
    if (picker_.is_open()) {
      view_->refresh_picker(*this);
    }
  }

  if (picker_.is_open()) {
    const SelectableCloseReason reason =
        // An open picker closes when the robot is enabled (the Robot-contact lock) just as when the link
        // drops: it can no longer select anything.
        picker_.tick(now_ms(), link_connected_ && link_synced_, state_.options().count());
    if (reason != SelectableCloseReason::kNone) {
      view_->close_picker();
      flash_index_ = -1;
      if (reason == SelectableCloseReason::kIdle ||
          reason == SelectableCloseReason::kDisconnected ||
          reason == SelectableCloseReason::kNoOptions) {
        debug_log_trace_linef("[Selectable] %s: picker closed (%s)", options_topic_,
                              reason == SelectableCloseReason::kIdle           ? "idle"
                              : reason == SelectableCloseReason::kDisconnected ? "disconnected"
                                                                               : "no options");
      }
    }
  }
}

// ============================================================================
// Actions
// ============================================================================

// Kept apart from nt4_tap_may_publish()'s log-once: this line also says which tap, the card's
// tracked link bits and how many options there are, which is what tells "no options" from a lost link.
void NT4Selectable::log_ignored_tap(const char *what, const char *why) {
  if (!logged_ignored_tap_) {
    logged_ignored_tap_ = true;
    debug_log_trace_linef(
        "[Selectable] %s: %s%s ignored (connected=%d synced=%d publisher=%d options=%u)",
        options_topic_, what, why, link_connected_ ? 1 : 0, link_synced_ ? 1 : 0,
        pubuid_ != NT4_INVALID_PUBUID ? 1 : 0, static_cast<unsigned>(state_.options().count()));
  }
}

void NT4Selectable::refresh_link() {
  // Re-read the link now: poll() may not have run since it changed.
  if (update_link()) {
    dirty_ = true;
  }
}

bool NT4Selectable::request_open() {
  if (button_group_mode()) {
    return false;  // a button group has no picker: it selects through select_direct()
  }
  refresh_link();
  if (picker_.is_open()) {
    return false;  // e.g. the second tap of a double tap
  }
  if (!picker_.request_open(now_ms(), state_.can_open())) {
    log_ignored_tap("tap");
    return false;
  }
  logged_ignored_tap_ = false;
  flash_index_ = -1;
  view_->open_picker(*this);
  return true;
}

SelectableTapResult NT4Selectable::select(size_t index) {
  refresh_link();
  if (!picker_.row_tap_allowed(now_ms())) {
    return SelectableTapResult::kIgnored;  // closed, flashing, or inside the settle guard
  }
  if (state_.options().at(index) == nullptr) {
    return SelectableTapResult::kBadIndex;
  }
  return send_selection(index);
}

SelectableTapResult NT4Selectable::select_direct(size_t index) {
  if (!button_group_mode()) {
    return SelectableTapResult::kIgnored;  // a selectable selects through its picker's rows
  }
  refresh_link();
  if (index >= SelectableLimits::kMaxButtonGroupOptions || state_.options().at(index) == nullptr) {
    return SelectableTapResult::kBadIndex;
  }
  return send_selection(index);
}

SelectableTapResult NT4Selectable::send_selection(size_t index) {
  const bool group = button_group_mode();
  const char *tap = group ? "button tap" : "row tap";
  // The exact option string (never a shortened display copy), or NULL if the tap guard (connected
  // + clock offset + publisher) is not met, or a group's list is too long for buttons.
  const char *text = group ? state_.button_select_text(index) : state_.select_text(index);
  // The shared widget write gate at the send itself (src/nt4_widgets/nt4_tap_gate.h), read live
  // rather than through the card's tracked bits.
  if (!nt4_link_allows_publish(pubuid_) || text == nullptr) {
    log_ignored_tap(tap);
    return SelectableTapResult::kIgnored;
  }
  if (!nt4_publish_string_set(pubuid_, text)) {
    log_ignored_tap(tap, " (send refused)");
    return SelectableTapResult::kSendFailed;
  }
  logged_ignored_tap_ = false;

  // The server never echoes our own write: the unconfirmed state lasts until the robot's
  // selected/value changes (SelectableState::on_value).
  state_.on_sent(index);
  flash_index_ = static_cast<int>(index);
  if (group) {
    direct_flash_ = true;
    direct_flash_until_ms_ = now_ms() + SelectableLimits::kRowFlashMs;
  } else {
    picker_.begin_select(now_ms());
  }
  dirty_ = false;
  view_->show_card(state_.card());
  if (!group) {
    view_->refresh_picker(*this);
  }
  return SelectableTapResult::kSent;
}

void NT4Selectable::touch_picker() {
  picker_.touch(now_ms());
}

void NT4Selectable::close_picker() {
  if (picker_.is_open()) {
    picker_.close();
    flash_index_ = -1;
    view_->close_picker();
  }
}

lv_obj_t *NT4Selectable::object() const {
  return view_ != nullptr ? view_->object() : nullptr;
}
