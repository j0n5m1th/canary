#pragma once

#include <stdint.h>

#include "../../fake_flash.h"

// log_store.cpp reads flash through XIP_BASE + offset: here that is the fake flash array.
#define XIP_BASE ((uintptr_t)fake_flash_base())
