// SPDX-License-Identifier: MIT
//
// psram_alloc — from the call on, C++ `new` in the calling task takes PSRAM
// first (internal RAM if PSRAM is full). Only for tasks that never touch
// their heap objects with the cache disabled (no flash writes, no ISRs on
// them). `delete` frees either kind.
#pragma once

namespace beachref::mem {

void prefer_psram_for_this_task();

}  // namespace beachref::mem
