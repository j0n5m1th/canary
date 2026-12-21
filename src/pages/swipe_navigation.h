#pragma once

#include "pages/page_transition.h"

// For page_manager.cpp's page change only: the slide direction of the swipe that requested it
// (page_manager_request_page()), or kNone if there was none or it is stale
// (page_transition::kHintValidMs). The hint is spent either way.
page_transition::Direction swipe_navigation_take_slide();
