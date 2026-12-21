// The real presentation of NT4Selectable in SelectableMode::kButtonGroup: the LVGL button group
// (LVButtonGroup, widgets/lv_button_group.h) behind the SelectableView seam declared in
// nt4_selectable.h. NT4Selectable owns every NT4 and state-machine concern; this file only draws
// what it is told (from the owner's const accessors) and reports a button tap to it
// (NT4Selectable::select_direct()). There is no picker, no overlay, no idle timer and no
// navigation gate: the picker-side methods of the seam are never called and do nothing.
//
// Flash-resident on purpose (not in ld/default_text_excludes.incl): a tap and a repaint are a few
// times a second at most.

#include "nt4_selectable.h"

#include "widgets/lv_button_group.h"
#include "widgets/lv_pool_allocated.h"

namespace {

// Pool-allocated like its owner (LVPoolAllocated): the C heap is tiny.
class NT4ButtonGroupView final : public SelectableView, public LVPoolAllocated {
public:
  NT4ButtonGroupView(lv_obj_t *parent, const char *key, NT4Selectable &owner)
      : group_(parent, key, &NT4ButtonGroupView::on_button, this), owner_(owner) {}

  lv_obj_t *object() const override {
    return group_.object();
  }

  void show_card(const SelectableCard &card) override {
    const SelectableState &state = owner_.state();

    LVButtonGroupModel model;
    model.dimmed = card.dimmed;
    switch (state.button_group_content()) {
      case ButtonGroupContent::kNoData:
        model.message = kSelectableTextNone;
        break;
      case ButtonGroupContent::kNoOptions:
        model.message = kSelectableTextNoOptions;
        break;
      case ButtonGroupContent::kTooMany:
        selectable_format_too_many(too_many_text_, sizeof(too_many_text_), state.options().count(),
                                   state.options().truncated());
        model.message = too_many_text_;
        model.message_is_warning = true;
        break;
      case ButtonGroupContent::kButtons:
        model.options = &state.options();
        model.selected = state.selection_index();
        model.unconfirmed = state.unconfirmed();
        model.default_index = state.default_index();
        model.flash = owner_.flash_index();
        break;
    }
    group_.show(model);
  }

  // No picker in this mode.
  void open_picker(const NT4Selectable &) override {}

  void refresh_picker(const NT4Selectable &) override {}

  void close_picker() override {}

private:
  LVButtonGroup group_;
  NT4Selectable &owner_;
  char too_many_text_[kSelectableTooManyTextBytes] = {};

  static void on_button(void *user, size_t index) {
    static_cast<NT4ButtonGroupView *>(user)->owner_.select_direct(index);
  }
};

}  // namespace

SelectableView *create_button_group_view(lv_obj_t *parent, const char *key, NT4Selectable &owner) {
  return new NT4ButtonGroupView(parent, key, owner);
}
