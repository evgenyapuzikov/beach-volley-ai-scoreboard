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

/// Over-aligned types (alignas above the default): the same choice of heap.
/// heap_caps_free() (std::free) takes aligned blocks too.
void* try_allocate_aligned(std::size_t n, std::align_val_t al) {
  if (n == 0) n = 1;
  const auto align = static_cast<std::size_t>(al);
  void* p = nullptr;
  if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED &&
      pvTaskGetThreadLocalStoragePointer(nullptr, kSlot) == &g_marker)
    p = heap_caps_aligned_alloc(align, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_aligned_alloc(align, n, MALLOC_CAP_DEFAULT);
  return p;
}

void* allocate_aligned(std::size_t n, std::align_val_t al) {
  void* p = try_allocate_aligned(n, al);
  if (!p) abort();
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

void* operator new(std::size_t n, std::align_val_t al) { return allocate_aligned(n, al); }
void* operator new[](std::size_t n, std::align_val_t al) { return allocate_aligned(n, al); }
void* operator new(std::size_t n, std::align_val_t al, const std::nothrow_t&) noexcept {
  return try_allocate_aligned(n, al);
}
void* operator new[](std::size_t n, std::align_val_t al, const std::nothrow_t&) noexcept {
  return try_allocate_aligned(n, al);
}
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { std::free(p); }
