// SPDX-License-Identifier: MIT
#include "psram_alloc/psram_alloc.hpp"

#include <cstdlib>
#include <new>

#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static_assert(CONFIG_FREERTOS_THREAD_LOCAL_STORAGE_POINTERS >= 3,
              "psram_alloc uses thread-local storage pointer 2 (sdkconfig.defaults)");

namespace {

constexpr BaseType_t kSlot = 2;  // 0 and 1 are left to ESP-IDF (pthread)
char g_marker;

void* try_allocate(std::size_t n) {
  if (n == 0) n = 1;
  void* p = nullptr;
  if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED &&
      pvTaskGetThreadLocalStoragePointer(nullptr, kSlot) == &g_marker)
    p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = std::malloc(n);
  return p;
}

void* allocate(std::size_t n) {
  void* p = try_allocate(n);
  if (!p) abort();  // no exceptions in this build: as the default operator new
  return p;
}

}  // namespace

namespace beachref::mem {

void prefer_psram_for_this_task() { vTaskSetThreadLocalStoragePointer(nullptr, kSlot, &g_marker); }

PreferPsramScope::PreferPsramScope() : previous_(pvTaskGetThreadLocalStoragePointer(nullptr, kSlot)) {
  prefer_psram_for_this_task();
}

PreferPsramScope::~PreferPsramScope() { vTaskSetThreadLocalStoragePointer(nullptr, kSlot, previous_); }

}  // namespace beachref::mem

void* operator new(std::size_t n) { return allocate(n); }
void* operator new[](std::size_t n) { return allocate(n); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return try_allocate(n); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return try_allocate(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }
