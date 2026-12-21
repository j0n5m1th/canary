// The real presentation of NT4Selectable: the LVGL card (LVSelectableCard) in the page grid and the
// picker overlay (LVSelectablePicker) on the top layer, behind the SelectableView seam declared in
// nt4_selectable.h. NT4Selectable owns every NT4 and state-machine concern; this file only draws
// what it is told and reports taps to it.
//
// Flash-resident on purpose (not in ld/default_text_excludes.incl): a tap, an open and a refresh
// are a few times a second at most.

#include "nt4_selectable.h"

#include "widgets/page_modal.h"
#include "widgets/page_safe_area.h"
#include "widgets/lv_click_guard.h"
#include "widgets/lv_pool_allocated.h"
#include "widgets/lv_selectable.h"

namespace {

// Pool-allocated like its owner and its picker (LVPoolAllocated): the C heap is tiny.
class NT4SelectableView final : public SelectableView, public LVPoolAllocated {
public:
  NT4SelectableView(lv_obj_t *parent, const char *key, NT4Selectable &owner)
      : card_(parent, key, &NT4SelectableView::on_card_clicked, this), owner_(owner) {}

  ~NT4SelectableView() override {
    close_picker();
  }

  lv_obj_t *object() const override {
    return card_.object();
  }

  void show_card(const SelectableCard &card) override {
    card_.show(card);
  }

  void open_picker(const NT4Selectable &owner) override {
    close_picker();  // never two overlays for one selectable
    const LVSelectablePickerListener listener{&NT4SelectableView::on_row,
                                              &NT4SelectableView::on_close,
                                              &NT4SelectableView::on_touch, this};
    picker_ = new LVSelectablePicker(listener, model_of(owner));
    modal_.acquire();
  }

  void refresh_picker(const NT4Selectable &owner) override {
    if (picker_ != nullptr) {
      picker_->update(model_of(owner));
    }
  }

  void close_picker() override {
    if (picker_ == nullptr) {
      return;
    }
    LVSelectablePicker *picker = picker_;
    picker_ = nullptr;  // before the delete: nothing can reach a half-dead picker
    delete picker;
    modal_.release();
  }

private:
  LVSelectableCard card_;
  NT4Selectable &owner_;
  LVSelectablePicker *picker_ = nullptr;
  PageModalHold modal_;  // the navigation gate, held while the picker is open

  static LVSelectablePickerModel model_of(const NT4Selectable &owner) {
    LVSelectablePickerModel model;
    model.options = &owner.state().options();
    model.highlight = owner.state().highlight_index();
    model.default_index = owner.state().default_index();
    model.unconfirmed = owner.state().unconfirmed();
    model.flash = owner.flash_index();
    model.title = owner.key();
    model.inset_px = PAGE_MANAGER_SAFE_AREA_INSET_PX;
    return model;
  }

  static void on_card_clicked(lv_event_t *e) {
    auto *self = static_cast<NT4SelectableView *>(lv_event_get_user_data(e));
    // A click that ends a swipe, or a touch that only woke a dark screen, does not open it.
    if (self != nullptr && lv_click_guard_accept(e)) {
      self->owner_.request_open();
    }
  }

  static void on_row(void *user, size_t index) {
    static_cast<NT4SelectableView *>(user)->owner_.select(index);
  }

  static void on_close(void *user) {
    static_cast<NT4SelectableView *>(user)->owner_.close_picker();
  }

  static void on_touch(void *user) {
    static_cast<NT4SelectableView *>(user)->owner_.touch_picker();
  }
};

}  // namespace

SelectableView *create_selectable_view(lv_obj_t *parent, const char *key, NT4Selectable &owner) {
  return new NT4SelectableView(parent, key, owner);
}
