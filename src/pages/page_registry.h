#pragma once

#include <cstddef>

#include "pages/page.h"

// The pages compiled into this firmware -- "standard" pages like FMS
// (the default) and, eventually, a CTRE Swerve page. A future
// user-published page (parsed from NT4-published topics at runtime)
// fills the exact same PageDescriptor shape; it just won't come from
// this table.

extern const PageDescriptor kBuiltinPages[];
extern const size_t kBuiltinPageCount;
