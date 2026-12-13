// SPDX-License-Identifier: MIT
//
// psram_alloc — from the call on, C++ `new` in the calling task takes PSRAM
// first (internal RAM if PSRAM is full). Only for tasks that never touch
// their heap objects with the cache disabled (no flash writes, no ISRs on
// them). `delete` frees either kind.
#pragma once

namespace beachref::mem {

void prefer_psram_for_this_task();

/// The same for one scope only: objects created while it lives (e.g. a
/// model's interpreter, set up once by the main task) go to PSRAM.
class PreferPsramScope {
 public:
  PreferPsramScope();
  ~PreferPsramScope();
  PreferPsramScope(const PreferPsramScope&) = delete;
  PreferPsramScope& operator=(const PreferPsramScope&) = delete;

 private:
  void* previous_;
};

}  // namespace beachref::mem
