#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_publish.h"  // NT4_INVALID_PUBUID
#include "nt4/nt4_topics.h"
#include "widgets/lv_pool_allocated.h"
#include "widgets/selectable_state.h"

class NT4Selectable;

// How a Selectable is drawn and operated: the selectable (a card; a tap opens a picker; a row tap
// selects) or the button group (every option its own button, a tap selects at once; no picker, no
// overlay, no idle timer). Everything else -- the NT4 topics, the subscription, the publisher, the
// state machine, the tap guard, the unconfirmed / confirmed rules -- is the same code.
enum class SelectableMode : uint8_t {
  kSelectable,
  kButtonGroup,
};

// The presentation seam of the Selectable. NT4Selectable owns every
// NT4 and state-machine concern; a SelectableView only draws: the card at
// rest in the page grid, and the picker overlay while it is open. It reads
// what to show from the owner's const accessors and reports taps through the
// owner's action methods (request_open(), select(), touch_picker(),
// close_picker()). The view is created by create_selectable_view() when the
// widget is built and deleted (picker overlay included) when it is destroyed.
//
// The two implementations deliberately live in unpaired translation units,
// nt4_selectable_view.cpp and nt4_button_group_view.cpp: each is a file-private
// class handed out only through its factory below, so it gets no header of its
// own -- this seam is the whole interface between the owner and the drawing,
// and giving each .cpp a header would invite callers past the owner. The name
// follows the Selectable* domain family (widgets/selectable_state.h), not the
// NT4-prefixed widget kinds: it draws and reports taps, and touches no NT4 of
// its own -- all state comes through the owner's accessors.
//
// All methods run on the main loop (LVGL's thread); none may block.
class SelectableView {
public:
  virtual ~SelectableView() = default;

  // The card's root object (the grid cell). The page manager places it,
  // and page_last_touch_is_on_long_press_owner() hit-tests it so a double
  // tap on the card is two taps and not the diagnostics shortcut.
  virtual lv_obj_t *object() const = 0;

  // The card's content changed (or this is the first call): repaint it
  // from `card` (state, text, dimmed, tappable, default marker). May be
  // called with an unchanged card; skip the work then. `card.text` is only
  // valid during the call: copy it (lv_label_set_text copies).
  virtual void show_card(const SelectableCard &card) = 0;

  // The picker was just opened (owner.picker().is_open() is true): build
  // the overlay (parent: lv_layer_top(), never the page container) from
  // owner.state().options(), highlight owner.state().highlight_index(),
  // tag owner.state().default_index(), scroll the highlight into view.
  virtual void open_picker(const NT4Selectable &owner) = 0;

  // While the picker is open, something it shows changed: the option list
  // (rebuild the rows, keep the scroll position if the highlighted option
  // still exists), the robot's value / our unconfirmed choice (move the
  // check), or a row was just chosen (owner.flash_index() >= 0: flash it
  // for SelectableLimits::kRowFlashMs; the owner closes the picker when
  // the flash is over).
  virtual void refresh_picker(const NT4Selectable &owner) = 0;

  // Delete the overlay and everything hanging off it (the picker closed
  // for any reason, or the widget is being destroyed). Idempotent.
  virtual void close_picker() = 0;
};

// Builds the view for a widget. Defined in exactly one translation unit that
// the build links in: nt4_selectable_view.cpp, the real card and picker
// (widgets/lv_selectable.h).
// `owner` outlives the view; key is the card's label.
SelectableView *create_selectable_view(lv_obj_t *parent, const char *key, NT4Selectable &owner);

// The button group's view (nt4_button_group_view.cpp, widgets/lv_button_group.h), used for
// SelectableMode::kButtonGroup. It draws from the owner's const accessors on every show_card()
// (the card argument only carries `dimmed`); open_picker() / refresh_picker() / close_picker() are
// never called for it (no picker exists in this mode) and do nothing.
SelectableView *create_button_group_view(lv_obj_t *parent, const char *key, NT4Selectable &owner);

// What a row tap did.
enum class SelectableTapResult : uint8_t {
  kSent,        // published the option's exact string; the picker flashes the row, then closes
  kIgnored,     // picker not open / settle guard / tap guard not met: nothing happened
  kBadIndex,    // no such option
  kSendFailed,  // the transport refused the write (not connected): nothing changed, picker stays open
};

// NT4-integrated Selectable: the WPILib 2027 Tunables `Selectable`
// (Auto Selectable, ...) shown as a card with the current choice; a tap opens a
// picker of the robot's options (see SelectableView) and tapping a row writes
// the choice back.
//
// `topic` is the Selectable's BASE path (e.g. "/Tunables/Auto Selectable"): it
// has no value of its own, so, like NT4CommandButton, page_manager does not
// subscribe it and this widget owns what it reads:
//   <topic>/options          string[]
//   <topic>/selected/value   string
//   <topic>/default          string
// through ONE prefix subscription to "<topic>/" (every subscription this board
// sends is a prefix match): 1 of the page's 9 subscription slots
// (NT4_MAX_SUBSCRIPTIONS is 14: 3 permanent + 9 per page + 2 spare), released
// in the destructor only if its subscribe was granted, plus one dynamic string
// publisher, <topic>/selected/tune (retained). Up to four selectables fit on a
// page by layout (each is a one-row card; a page is capped at
// PAGE_MAX_WIDGETS); one that is refused a slot stays at "--".
//
// The confirmation of a choice is the robot's later <topic>/selected/value
// update: the ntcore server never echoes a client's own write, so this board
// never sees its own `tune`, and the robot republishes selected/value within
// ~100 ms of applying a request (not at all if the value does not change). The
// card therefore shows an "unconfirmed" choice until selected/value changes.
// See selectable_state.h for the full contract and its limits (at most 16
// options of at most 31 bytes: longer ones are ignored, never shortened).
//
// A tap only acts when NT4 is connected, the clock offset is known (an
// unsynced timestamp would lose "largest timestamp wins" and the robot would
// ignore the write) and the tune publisher exists.
//
// Reads are change-gated on each topic's value generation (a handful of
// lookups per main-loop pass); the clock is only read while the picker is
// open.
// The object is made from LVGL's memory pool, not the C heap (LVPoolAllocated): at 1 KB it is the
// largest widget by far, and the C heap is ~3.6 KB in all.
class NT4Selectable : public LVPoolAllocated {
public:
  NT4Selectable(lv_obj_t *parent, const char *key, const char *topic,
                SelectableMode mode = SelectableMode::kSelectable);

  ~NT4Selectable();

  // The one subscription this widget reads through ("<base>/", which delivers every leaf), or
  // nullptr for a base path too long to form the leaves. The page holds it for as long as the widget
  // is up (widget_factory_topics()); the widget only reads.
  const char *subscription_topic() const {
    return prefix_topic_[0] != '\0' ? prefix_topic_ : nullptr;
  }

  NT4Selectable(const NT4Selectable &) = delete;

  NT4Selectable &operator=(const NT4Selectable &) = delete;

  // Once per main-loop iteration: takes new options / value / default,
  // tracks the link, repaints the card when it changed, refreshes the
  // picker when what it shows changed, and runs the picker's lifecycle
  // (30 s idle close, close on disconnect / empty options).
  void poll();

  lv_obj_t *object() const;

  // ---- actions, called by the view's event handlers --------------------

  // A tap on the card. Opens the picker (view().open_picker()) if the tap
  // guard is met and there is at least one option. Returns whether it
  // opened. A tap that is ignored logs once to the trace channel.
  bool request_open();

  // A tap on row `index` of the open picker: publishes that option's exact
  // string (clock-synced timestamp) to <topic>/selected/tune. Ignored
  // during the 300 ms settle guard after opening, and while a chosen row
  // is flashing. On kSent the card shows the unconfirmed state.
  SelectableTapResult select(size_t index);

  // Any touch inside the overlay (a drag, a missed tap, the close
  // button): restarts the 30 s idle timer.
  void touch_picker();

  // The header close button (or the LCD147's close row): closes with no
  // change.
  void close_picker();

  // A tap on button `index` of the button group (SelectableMode::kButtonGroup only): the same
  // as select() without a picker around it. Publishes that option's exact string
  // (clock-synced timestamp) to <topic>/selected/tune and the card shows the unconfirmed state;
  // the button flashes for SelectableLimits::kRowFlashMs (flash_index()). There is no settle
  // guard (nothing opens before it) and a tap on the already-selected button publishes it again
  // (harmless: the robot suppresses an unchanged value). Ignored (kIgnored) unless the tap guard
  // is met or when the option list is too long for a group; kBadIndex for no such option.
  SelectableTapResult select_direct(size_t index);

  // ---- read access for the view ----------------------------------------

  const SelectableState &state() const {
    return state_;
  }
  const SelectablePicker &picker() const {
    return picker_;
  }
  bool picker_open() const {
    return picker_.is_open();
  }
  const char *key() const {
    return key_;
  }

  SelectableMode mode() const {
    return mode_;
  }
  bool button_group_mode() const {
    return mode_ == SelectableMode::kButtonGroup;
  }

  // The row (the picker) or button (the group) just chosen while its flash runs, else -1.
  int flash_index() const {
    return (picker_.flashing() || direct_flash_) ? flash_index_ : -1;
  }

private:
  // A leaf topic name (the longest, "<base>/selected/value", must fit
  // NT4_TOPIC_NAME_MAX, the table's name storage).
  static constexpr size_t kLeafTopicMax = NT4_TOPIC_NAME_MAX;

  SelectableMode mode_ = SelectableMode::kSelectable;
  SelectableView *view_ = nullptr;
  SelectableState state_;
  SelectablePicker picker_;

  char key_[32] = {};
  char prefix_topic_[kLeafTopicMax] = {};  // "<base>/": the one subscription the page holds
  char options_topic_[kLeafTopicMax] = {};
  char value_topic_[kLeafTopicMax] = {};
  char default_topic_[kLeafTopicMax] = {};
  nt4_topic_ref_t options_ref_ = {};
  nt4_topic_ref_t value_ref_ = {};
  nt4_topic_ref_t default_ref_ = {};
  uint32_t options_generation_ = 0;
  uint32_t value_generation_ = 0;
  uint32_t default_generation_ = 0;

  // The dynamic string publisher for <topic>/selected/tune, or
  // NT4_INVALID_PUBUID (pool full, or the base path too long to form it).
  uint32_t pubuid_ = NT4_INVALID_PUBUID;

  // Last link inputs given to state_, to notice a change.
  bool link_connected_ = false;
  bool link_synced_ = false;

  bool dirty_ = true;  // something the card shows changed
  int flash_index_ = -1;
  bool direct_flash_ =
      false;  // button group: flash_index_ is flashing until direct_flash_until_ms_
  uint32_t direct_flash_until_ms_ = 0;
  bool logged_ignored_tap_ = false;
  bool logged_truncated_ = false;

  void read_options();
  void read_value();
  void read_default();
  bool update_link();  // true if the link inputs changed
  uint32_t now_ms() const;
  void refresh_link();  // update_link(), marking the card dirty when it changed
  // The one send path behind select() and select_direct(), after each one's own guard: the shared
  // write gate, the exact option text, the publish, the unconfirmed state, the row/button flash
  // and the redraw.
  SelectableTapResult send_selection(size_t index);
  void log_ignored_tap(const char *what, const char *why = "");  // once per episode
};
