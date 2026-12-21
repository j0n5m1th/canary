#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// Pure decision logic behind the Selectable widget (NT4Selectable
// and its LVGL card/picker): no LVGL, no NT4, no clock reads -- every time is
// passed in as `now_ms` (a wrapping 32-bit millisecond count, compared with
// signed differences like command_button_state.h, so it is safe across the
// uint32 rollover) and every NT4 fact is passed in as a plain value, so all
// of it is host-tested exhaustively (tests/widgets/test_selectable_state.cpp).
//
// What a WPILib 2027 Selectable is on the wire (verified live on the sim),
// under a base path such as "/Tunables/Auto Selectable":
//   options          string[]  robot-published, robot order, may be [] and may
//                              change at runtime
//   default          string    '' when there is no default
//   selected/value   string    the robot's confirmed echo of the last request
//   selected/tune    string    the INPUT: this board publishes it (a retained
//                              string) and writes an option's exact name
// The robot accepts any string (even one not in `options`) and echoes it on
// selected/value within ~100 ms; the ntcore server never echoes a client's own
// write, so the board never sees its own `tune` and the ONLY confirmation is
// the later selected/value update. Effective choice = value if it is in
// options, else default if non-empty, else none.
//
// LIMITS (product contract, documented in docs/nt4-api.md and docs/internals/behavior.md; the
// NT4 layer enforces the same numbers with NT4_OPTION_LIST_* in
// nt4/nt4_topics.h, and NT4Selectable static_asserts they agree):
//   - at most kMaxOptions (16) options; later ones are ignored,
//   - each option at most kMaxOptionBytes (31) BYTES. A longer option is
//     skipped, never shortened: what a row tap publishes is the robot's exact
//     string, and a shortened one would select something else.
//   - the on-screen text of a long option is cut by the label's own ellipsis
//     (display only); the model never holds a shortened copy.
struct SelectableLimits {
  static constexpr size_t kMaxOptions = 16;
  static constexpr size_t kMaxOptionBytes = 31;
  static constexpr size_t kOptionBufBytes = kMaxOptionBytes + 1;

  // Display copies of selected/value and default (these may be any string
  // the robot publishes, not only an option): longer ones are cut at this
  // many bytes for display; they can never equal an option (> 31 bytes).
  static constexpr size_t kTextBufBytes = 64;

  // The picker closes by itself after this long without a touch (a touch
  // anywhere in it restarts the timer). Product decision: 30 s.
  static constexpr uint32_t kIdleCloseMs = 30000;

  // Row taps are ignored for this long after the picker opens, so the
  // second tap of a quick pair of taps on the card cannot pick a row.
  static constexpr uint32_t kSettleMs = 300;

  // How long a tapped row stays highlighted before the picker closes.
  static constexpr uint32_t kRowFlashMs = 120;

  // Page navigation (swipes) stays suppressed this long after the picker
  // closes: a drag that began inside it ends after it, and a touch that
  // closed it (a close-button tap, a row tap) must not also act on the page.
  static constexpr uint32_t kNavigationHoldoffMs = 450;

  // The BUTTON GROUP rendering of a Selectable (WidgetType "button_group",
  // nt4_selectable.h's SelectableMode::kButtonGroup) shows every option as its own button, so it
  // is meant for short lists: more than this many options (the default included) and it shows a
  // "too many options" message instead of buttons. The selectable (card + picker) is the widget for
  // longer lists. The option store itself is unchanged (up to kMaxOptions).
  static constexpr size_t kMaxButtonGroupOptions = 4;
};

// Text shown for the two content-less cards.
inline constexpr const char kSelectableTextNone[] = "--";
inline constexpr const char kSelectableTextNoOptions[] = "no options";

// The button group's message for a list it will not draw as buttons (see
// selectable_format_too_many()).
inline constexpr const char kSelectableTextTooMany[] = "Too many options";

// Room for "Too many options (16+)" and its NUL.
inline constexpr size_t kSelectableTooManyTextBytes = 32;

namespace selectable_detail {

// Copies src (NULL = "") into dst[cap] NUL-terminated, cutting at cap-1
// bytes. Returns true if it had to cut.
inline bool copy_clamped(char *dst, size_t cap, const char *src) {
  const size_t n = src != nullptr ? std::strlen(src) : 0;
  const size_t k = n < cap - 1 ? n : cap - 1;
  if (k != 0) {
    std::memcpy(dst, src, k);
  }
  dst[k] = '\0';
  return k != n;
}

// now - then >= 0 in wrapping 32-bit arithmetic.
inline bool reached(uint32_t now_ms, uint32_t deadline_ms) {
  return static_cast<int32_t>(now_ms - deadline_ms) >= 0;
}

}  // namespace selectable_detail

// "Too many options (N)" into out[cap], N being the number of options the board holds; "N+" when the
// board had to ignore some of the robot's (more than kMaxOptions, or over-long ones: `truncated`).
// Always NUL-terminated, cut to fit.
inline void selectable_format_too_many(char *out, size_t cap, size_t count, bool truncated) {
  if (out == nullptr || cap == 0) {
    return;
  }
  char digits[12];
  size_t n = 0;
  size_t value = count;
  do {
    digits[n++] = static_cast<char>('0' + value % 10);
    value /= 10;
  } while (value != 0 && n < sizeof(digits));

  size_t used = 0;
  const auto put = [&](char c) {
    if (used + 1 < cap) {
      out[used++] = c;
    }
  };
  for (const char *p = kSelectableTextTooMany; *p != '\0'; ++p) {
    put(*p);
  }
  put(' ');
  put('(');
  while (n != 0) {
    put(digits[--n]);
  }
  if (truncated) {
    put('+');
  }
  put(')');
  out[used] = '\0';
}

// ============================================================================
// The option list
// ============================================================================

// Up to 16 options of up to 31 bytes, in the robot's order (never sorted).
class SelectableOptions {
public:
  void clear() {
    count_ = 0;
    truncated_ = false;
  }

  // Appends one option. Returns false -- and sets truncated() -- if the
  // list already has kMaxOptions, or text is NULL or longer than
  // kMaxOptionBytes (skipped, never shortened). An empty string is a valid
  // option (the robot decides).
  bool add(const char *text) {
    if (text == nullptr || count_ >= SelectableLimits::kMaxOptions ||
        std::strlen(text) > SelectableLimits::kMaxOptionBytes) {
      truncated_ = true;
      return false;
    }
    selectable_detail::copy_clamped(items_[count_], SelectableLimits::kOptionBufBytes, text);
    ++count_;
    return true;
  }

  size_t count() const {
    return count_;
  }

  // True if any option of the robot's list is missing from this one (too
  // many, or over 31 bytes). Informational (a trace line, a docs promise).
  bool truncated() const {
    return truncated_;
  }

  // The option's exact string, or NULL if index is out of range.
  const char *at(size_t index) const {
    return index < count_ ? items_[index] : nullptr;
  }

  // Exact (byte-for-byte) match; -1 if none, or text is NULL.
  int index_of(const char *text) const {
    if (text == nullptr) {
      return -1;
    }
    for (size_t i = 0; i < count_; ++i) {
      if (std::strcmp(items_[i], text) == 0) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }

  bool equals(const SelectableOptions &other) const {
    if (count_ != other.count_ || truncated_ != other.truncated_) {
      return false;
    }
    for (size_t i = 0; i < count_; ++i) {
      if (std::strcmp(items_[i], other.items_[i]) != 0) {
        return false;
      }
    }
    return true;
  }

private:
  char items_[SelectableLimits::kMaxOptions][SelectableLimits::kOptionBufBytes] = {};
  uint8_t count_ = 0;
  bool truncated_ = false;
};

// ============================================================================
// The card
// ============================================================================

enum class SelectableCardState : uint8_t {
  kNoData,        // options not received yet: "--", not tappable
  kEmptyOptions,  // the robot published []: "no options", not tappable
  kDisconnected,  // NT4 is down: last value (or "--"), dimmed, not tappable
  kNoSelection,   // options present, no value, no default: "--", tappable
  kDefault,       // nothing chosen; showing the robot's default (+ marker)
  kConfirmed,     // selected/value is in options: showing it
  kUnconfirmed,   // we sent a choice, the robot has not replied yet
  kNotInOptions,  // selected/value is not in options: shown as-is
};

// What the card should show right now. `text` is never NULL and stays valid
// until the next call that changes the state object.
struct SelectableCard {
  SelectableCardState state = SelectableCardState::kNoData;
  const char *text = kSelectableTextNone;

  // The tap guard (connected + clock synced + publisher) is not met:
  // paint the card dimmed. A tap does nothing (the widget logs once).
  bool dimmed = true;

  // A tap on the card opens the picker.
  bool tappable = false;

  // kDefault: draw the small dim "default" marker beside the text.
  bool default_marker = false;
};

// What the BUTTON GROUP rendering of a Selectable draws in place of (or as) its buttons.
enum class ButtonGroupContent : uint8_t {
  kNoData,     // options not received yet: "--", no buttons
  kNoOptions,  // the robot published []: "no options", no buttons
  kTooMany,    // more options than buttons fit (SelectableLimits::kMaxButtonGroupOptions)
  kButtons,    // one button per option
};

// Everything the widget knows about one Selectable, and the rules that turn
// it into a card and into what a row tap publishes.
class SelectableState {
public:
  // --- inputs, one per NT4 fact ----------------------------------------

  // The link: connected = NT4 session open; clock_synced =
  // nt4_clock_sync_has_offset() (an unsynced timestamp would lose "largest
  // timestamp wins" and the robot would ignore the write);
  // publisher = the selected/tune publisher exists (pool not exhausted).
  // Losing the connection also forgets an unconfirmed choice: it may never
  // have arrived, and the robot's value is the truth again on reconnect.
  void on_link(bool connected, bool clock_synced, bool publisher_present) {
    if (connected_ && !connected) {
      pending_ = false;
    }
    connected_ = connected;
    clock_synced_ = clock_synced;
    publisher_ = publisher_present;
  }

  // Replaces the option list: begin_options(), add_option() once per
  // element in the robot's order, end_options(). valid=true after the end.
  void begin_options() {
    options_.clear();
  }

  bool add_option(const char *text) {
    return options_.add(text);
  }

  // (The NT4 layer already kept at most 16 options of at most 31 bytes: see
  // NT4_OPTION_LIST_* in nt4/nt4_topics.h. truncated() here only reports
  // options add_option() itself refused.)
  void end_options() {
    options_valid_ = true;
    // An unconfirmed choice that is no longer on offer is forgotten.
    if (pending_ && options_.index_of(pending_text_) < 0) {
      pending_ = false;
    }
  }

  // The options topic has no (array) value: back to "no data".
  void invalidate_options() {
    options_.clear();
    options_valid_ = false;
    pending_ = false;
  }

  // selected/value changed (any delivery, even an equal string): the
  // robot's word always wins over our unconfirmed choice. NULL or "" = no
  // value yet.
  void on_value(const char *text) {
    pending_ = false;
    has_value_ = text != nullptr && text[0] != '\0';
    selectable_detail::copy_clamped(value_, sizeof(value_), has_value_ ? text : "");
  }

  // selected/value has no (string) value at all.
  void clear_value() {
    on_value(nullptr);
  }

  // default changed. NULL or "" = no default.
  void on_default(const char *text) {
    has_default_ = text != nullptr && text[0] != '\0';
    selectable_detail::copy_clamped(default_, sizeof(default_), has_default_ ? text : "");
  }

  // --- the tap guard ---------------------------------------------------

  // A tap may act (open the picker, publish) only when connected, the
  // clock offset is known and the tune publisher exists: same guard as
  // NT4CommandButton.
  bool tap_allowed() const {
    return connected_ && clock_synced_ && publisher_;
  }

  // The picker may open: guard met, options known and at least one.
  bool can_open() const {
    return tap_allowed() && options_valid_ && options_.count() != 0;
  }

  // --- what a row tap publishes ----------------------------------------

  // The exact option string a tap on row `index` publishes, or NULL if the
  // guard is not met or index is out of range. Valid until the options
  // change.
  const char *select_text(size_t index) const {
    return tap_allowed() ? options_.at(index) : nullptr;
  }

  // Call after select_text()'s string was actually handed to the
  // transport. Enters the unconfirmed state, unless the robot's value
  // already is that option: writing the value already selected produces no
  // echo, so it stays confirmed (and the default is not "already
  // selected": a robot with value '' does echo a write of its default).
  void on_sent(size_t index) {
    const char *text = options_.at(index);
    if (text == nullptr) {
      return;
    }
    if (has_value_ && std::strcmp(value_, text) == 0) {
      pending_ = false;
      return;
    }
    selectable_detail::copy_clamped(pending_text_, sizeof(pending_text_), text);
    pending_ = true;
  }

  // --- the button group's rules ----------------------------------------

  // The option list is short enough to be drawn as buttons: at least one option and at most
  // kMaxButtonGroupOptions (the robot's default is one of the options, or none).
  bool fits_button_group() const {
    return options_valid_ && options_.count() != 0 &&
           options_.count() <= SelectableLimits::kMaxButtonGroupOptions;
  }

  // What the button group shows right now (the link only dims it, see card().dimmed).
  ButtonGroupContent button_group_content() const {
    if (!options_valid_) {
      return ButtonGroupContent::kNoData;
    }
    if (options_.count() == 0) {
      return ButtonGroupContent::kNoOptions;
    }
    return fits_button_group() ? ButtonGroupContent::kButtons : ButtonGroupContent::kTooMany;
  }

  // What a tap on button `index` publishes: select_text(), but never for a list the group shows
  // as "too many options" (there are no buttons then, whatever index is asked).
  const char *button_select_text(size_t index) const {
    return fits_button_group() ? select_text(index) : nullptr;
  }

  // --- outputs ---------------------------------------------------------

  const SelectableOptions &options() const {
    return options_;
  }
  bool options_valid() const {
    return options_valid_;
  }
  bool unconfirmed() const {
    return pending_;
  }

  // The row the picker draws as selected: our unconfirmed choice, else the
  // robot's value if it is an option, else the default if it is one; -1 if
  // none of these is on offer.
  int highlight_index() const {
    if (pending_) {
      return options_.index_of(pending_text_);
    }
    if (has_value_) {
      const int i = options_.index_of(value_);
      if (i >= 0) {
        return i;
      }
    }
    return has_default_ ? options_.index_of(default_) : -1;
  }

  // The button the button group draws as selected: our unconfirmed choice, else the robot's
  // value if it is an option, else (only when the robot has no value at all) the default. Unlike
  // highlight_index() a value that is NOT an option selects nothing (-1): the group never
  // pretends the default is chosen while the robot says something else.
  int selection_index() const {
    if (pending_) {
      return options_.index_of(pending_text_);
    }
    if (has_value_) {
      return options_.index_of(value_);
    }
    return has_default_ ? options_.index_of(default_) : -1;
  }

  // The row of the robot's default (for the picker's small tag); -1 if
  // there is none or it is not an option.
  int default_index() const {
    return has_default_ ? options_.index_of(default_) : -1;
  }

  SelectableCard card() const {
    SelectableCard c;
    c.dimmed = !tap_allowed();

    // The card's content, before the link is considered.
    if (!options_valid_) {
      c.state = SelectableCardState::kNoData;
      c.text = kSelectableTextNone;
    } else if (options_.count() == 0) {
      c.state = SelectableCardState::kEmptyOptions;
      c.text = kSelectableTextNoOptions;
    } else if (pending_) {
      c.state = SelectableCardState::kUnconfirmed;
      c.text = pending_text_;
    } else if (has_value_) {
      const int i = options_.index_of(value_);
      if (i >= 0) {
        c.state = SelectableCardState::kConfirmed;
        c.text = options_.at(static_cast<size_t>(i));
      } else {
        c.state = SelectableCardState::kNotInOptions;
        c.text = value_;
      }
    } else if (has_default_) {
      c.state = SelectableCardState::kDefault;
      c.text = default_;
      c.default_marker = true;
    } else {
      c.state = SelectableCardState::kNoSelection;
      c.text = kSelectableTextNone;
    }

    c.tappable = !c.dimmed && c.state != SelectableCardState::kNoData &&
                 c.state != SelectableCardState::kEmptyOptions;

    if (!connected_) {
      // The last known value stays readable (dimmed); nothing else
      // carries over.
      const bool has_content = c.state == SelectableCardState::kConfirmed ||
                               c.state == SelectableCardState::kNotInOptions ||
                               c.state == SelectableCardState::kDefault;
      c.state = SelectableCardState::kDisconnected;
      c.default_marker = false;
      if (!has_content) {
        c.text = kSelectableTextNone;
      }
    }
    return c;
  }

private:
  SelectableOptions options_;
  bool options_valid_ = false;

  char value_[SelectableLimits::kTextBufBytes] = {};
  bool has_value_ = false;
  char default_[SelectableLimits::kTextBufBytes] = {};
  bool has_default_ = false;

  char pending_text_[SelectableLimits::kOptionBufBytes] = {};
  bool pending_ = false;

  bool connected_ = false;
  bool clock_synced_ = false;
  bool publisher_ = false;
};

// ============================================================================
// The picker's lifecycle
// ============================================================================

// Why a picker closed (the value tick() returns on the call that closes it).
enum class SelectableCloseReason : uint8_t {
  kNone,          // still open (or not open)
  kUser,          // close(): the header close button, page change, ...
  kSelected,      // a row was chosen and its flash finished
  kIdle,          // kIdleCloseMs without a touch
  kDisconnected,  // NT4 dropped
  kNoOptions,     // the option list became empty / unknown
};

// Open / settle / flash / idle-close timing of the picker, with no UI. The
// owner calls tick() every poll; the UI calls the other methods from its
// event handlers. A tap that is ignored returns false and changes nothing.
class SelectablePicker {
public:
  bool is_open() const {
    return open_;
  }

  // Opens the picker (a tap on the card). `can_open` is
  // SelectableState::can_open(). Ignored if already open or not allowed.
  bool request_open(uint32_t now_ms, bool can_open) {
    if (open_ || !can_open) {
      return false;
    }
    open_ = true;
    flashing_ = false;
    opened_at_ms_ = now_ms;
    last_touch_ms_ = now_ms;
    return true;
  }

  // Any touch inside the overlay (including a drag, a missed tap and the
  // close button): restarts the idle timer.
  void touch(uint32_t now_ms) {
    if (open_) {
      last_touch_ms_ = now_ms;
    }
  }

  // Whether a tap on a row may select right now: open, past the settle
  // guard, and not already flashing a chosen row.
  bool row_tap_allowed(uint32_t now_ms) const {
    return open_ && !flashing_ &&
           selectable_detail::reached(now_ms, opened_at_ms_ + SelectableLimits::kSettleMs);
  }

  // A row was chosen (after the caller published): starts the row flash;
  // tick() closes the picker with kSelected when it has run. False (no
  // change) if row_tap_allowed() is not true. Selecting the already
  // selected option goes through here too: it still publishes and closes.
  bool begin_select(uint32_t now_ms) {
    if (!row_tap_allowed(now_ms)) {
      return false;
    }
    flashing_ = true;
    flash_until_ms_ = now_ms + SelectableLimits::kRowFlashMs;
    last_touch_ms_ = now_ms;
    return true;
  }

  bool flashing() const {
    return open_ && flashing_;
  }

  // Closes at once (the close button, a page change, the owner's
  // destructor). No-op if closed.
  void close() {
    open_ = false;
    flashing_ = false;
  }

  // Advances the lifecycle; returns why the picker closed on THIS call, or
  // kNone. Checked in this order: the link (disconnected), the options
  // (none), the finished row flash, the idle timeout.
  SelectableCloseReason tick(uint32_t now_ms, bool connected, size_t option_count) {
    if (!open_) {
      return SelectableCloseReason::kNone;
    }
    if (!connected) {
      close();
      return SelectableCloseReason::kDisconnected;
    }
    if (option_count == 0) {
      close();
      return SelectableCloseReason::kNoOptions;
    }
    if (flashing_ && selectable_detail::reached(now_ms, flash_until_ms_)) {
      close();
      return SelectableCloseReason::kSelected;
    }
    if (selectable_detail::reached(now_ms, last_touch_ms_ + SelectableLimits::kIdleCloseMs)) {
      close();
      return SelectableCloseReason::kIdle;
    }
    return SelectableCloseReason::kNone;
  }

private:
  bool open_ = false;
  bool flashing_ = false;
  uint32_t opened_at_ms_ = 0;
  uint32_t last_touch_ms_ = 0;
  uint32_t flash_until_ms_ = 0;
};

// ============================================================================
// Navigation suppression while the picker is open
// ============================================================================

// Decides whether page navigation (swipe left/right/up/down) must be ignored. The touch gesture tracker
// (drivers/common/touch_gesture.h) knows nothing about LVGL or the picker, so
// the navigation layer asks this. Suppressed while the picker is open, and
// for kNavigationHoldoffMs after it closes (a drag that began inside it ends
// after it).
class SelectableNavigationGate {
public:
  // Call once per main-loop pass with whether any picker is open.
  void update(bool picker_open, uint32_t now_ms) {
    if (open_ && !picker_open) {
      holdoff_until_ms_ = now_ms + SelectableLimits::kNavigationHoldoffMs;
      holdoff_ = true;
    }
    open_ = picker_open;
    // Forget an expired hold-off so a counter that runs on for 24 days
    // (the signed difference flips) cannot revive it.
    if (holdoff_ && selectable_detail::reached(now_ms, holdoff_until_ms_)) {
      holdoff_ = false;
    }
  }

  bool navigation_suppressed(uint32_t now_ms) const {
    if (open_) {
      return true;
    }
    return holdoff_ && !selectable_detail::reached(now_ms, holdoff_until_ms_);
  }

private:
  bool open_ = false;
  bool holdoff_ = false;
  uint32_t holdoff_until_ms_ = 0;
};
